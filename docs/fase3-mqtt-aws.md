# Arquitectura de Telemetría Dual: AWS IoT Core & Mosquitto EC2

## Descripción General
Este proyecto implementa una solución de telemetría IoT sobre el microcontrolador ESP32-S3,
diseñada para capturar la temperatura interna del SoC y transmitirla de forma periódica (cada 4 s)
hacia dos arquitecturas Cloud diferenciadas:

1. **AWS IoT Core (servicio gestionado, mTLS):** canal mTLS sobre el puerto 8883 con verificación
mutua de certificados X.509 (CA raíz de Amazon, certificado de cliente y clave privada RSA).
2. **Amazon EC2 + Mosquitto (broker propio, TLS):** canal seguro TLS sobre el puerto 8883
con validación del certificado del servidor mediante la CA propia (`CA_CERT`), sin requerir
certificados de cliente en la placa. El certificado del servidor incluye la IP elástica de la
EC2 en su SAN.

## Mejoras e Implementaciones Destacadas

**1. Envío y LED temporizados sin bloquear el bucle**

La transmisión periódica (cada 4 s) y el apagado del LED (a los 100 ms) se controlan con
temporizadores basados en `millis()` en lugar de `delay()`. Así `client.loop()` se ejecuta
continuamente, atiende los paquetes entrantes y envía el keep-alive, lo que evita que el broker
cierre la conexión por inactividad. Solo se usa `delay()` durante el arranque (espera del monitor
serie y de la conexión Wi-Fi) y en la pausa de 2 s entre reintentos de conexión.

**2. Reconexión automática**

El bucle principal comprueba en cada vuelta `client.connected()`. Si la conexión con el broker
se ha perdido, la restablece automáticamente, sin reiniciar la placa.

**3. Indicación del destino con el LED RGB**

Cada publicación correcta se indica con un pulso de 100 ms:
- **Aqua (R:0, G:255, B:255):** publicación en **AWS IoT Core** (mTLS).
- **Naranja (R:255, G:128, B:0):** publicación en **Mosquitto en EC2** (TLS).

**4. Procesamiento serverless con AWS Lambda, DynamoDB y Amazon SNS**

En AWS IoT Core, una regla de IoT con la sentencia SQL `SELECT *` sobre el topic `esp32/thing`
invoca por cada mensaje la función **AWS Lambda** `procesamiento_en_lambda` (Python, rol
`LabRole`), que:
- **Guarda la lectura** en la tabla NoSQL **Amazon DynamoDB** `TelemetriaESP32`.
- **Envía alertas por correo** mediante **Amazon SNS** (`AlertaTemperatura`):
- *Límite inferior:* si `temperatura < 36.5 °C`.
- *Límite superior:* si `temperatura > 40.0 °C`.

## Ejemplos de ejecución por el monitor serial

### Ejecución con AWS IoT Core (mTLS)
```text
[WiFi] Conectando a la red Wi-Fi: iPhone de Javier...
[WiFi] ¡Conectado! IP Placa: 172.20.10.6
[MQTT] Conectando a AWS IoT Core... ¡Conectado!
Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/thing] -> {"temperatura": 38.30}
Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/thing] -> {"temperatura": 37.30}
```

### Ejecución con Mosquitto en EC2 (TLS)
```text
[WiFi] Conectando a la red Wi-Fi: iPhone de Javier...
[WiFi] ¡Conectado! IP Placa: 172.20.10.6
[MQTT] Conectando al broker Mosquitto en EC2... ¡Conectado!
Enviando MQTT PUBLISH a x.x.x.x [esp32/mosquitto] -> {"temperatura": 35.30}
Enviando MQTT PUBLISH a x.x.x.x [esp32/mosquitto] -> {"temperatura": 34.40}
```

## Archivos

**`esp32_iot_core.cpp`**: Cliente MQTT sobre mTLS que publica la temperatura del ESP32-S3 en AWS IoT Core. Establece una conexión TLS con autenticación mutua (mTLS) sobre el puerto 8883 con el endpoint de AWS IoT Core y publica cada 4 s la temperatura interna del SoC en el topic `esp32/thing`, en formato JSON. El ESP32-S3 valida a AWS con `AmazonRootCA1` (`CA_CERT`) y se identifica ante AWS con el certificado (`CLIENT_CERT`) y la clave privada (`CLIENT_KEY`) del Thing. Cada mensaje activa una regla de IoT que invoca la función AWS Lambda `procesamiento_en_lambda`, que guarda la lectura en Amazon DynamoDB y envía alertas de temperatura por Amazon SNS. Cada publicación correcta se indica con un pulso de 100 ms del LED RGB en color aqua. @see esp32_mosquitto.cpp para el entorno equivalente con Mosquitto y TLS.

**`esp32_mosquitto.cpp`**: Cliente MQTT sobre TLS que publica la temperatura del ESP32-S3 en un broker Mosquitto en Amazon EC2. Establece un canal TLS sobre el puerto 8883 con el broker Mosquitto alojado en una instancia EC2 y publica cada 4 s la temperatura interna del SoC en el topic `esp32/mosquitto`, en formato JSON. La seguridad es TLS con autenticación del servidor: el ESP32-S3 valida el certificado del broker con la CA propia (`CA_CERT`) y todo el tráfico MQTT viaja cifrado. A diferencia del entorno de AWS IoT Core (mTLS), la placa no presenta certificado de cliente. Cada publicación correcta se indica con un pulso de 100 ms del LED RGB en color naranja. > **Nota:** Para que la validación del servidor funcione, el certificado `server.crt` de Mosquitto debe incluir la IP elástica de la EC2 (`x.x.x.x`) en su extensión Subject Alternative Name (SAN). @see esp32_iot_core.cpp para el entorno equivalente con AWS IoT Core y mTLS.

## Referencia de funciones

### `esp32_iot_core.cpp › void setup()`

Configuración inicial: monitor serie, LED, Wi-Fi y credenciales mTLS.

Pasos, en orden:
1. Inicia el puerto serie y configura el LED RGB integrado.
2. Conecta el ESP32-S3 a la red Wi-Fi en modo estación (STA) y espera a obtener IP.
3. Carga en `net` las credenciales mTLS: la CA de Amazon para validar al servidor, y el
certificado y la clave privada del Thing para identificarse ante AWS.
4. Indica a `client` el endpoint y el puerto. La conexión no se abre aquí, sino en
loop() mediante client.connect().

### `esp32_iot_core.cpp › void loop()`

Bucle principal: mantiene la conexión MQTT y publica la temperatura cada 4 s.

En cada vuelta:
1. Si no hay conexión, client.connect() realiza el handshake TCP, el handshake mTLS y el
CONNECT de MQTT. AWS comprueba el certificado y que la policy permita `iot:Connect`.
Si falla, muestra client.state() y espera 2 s antes de reintentar.
2. client.loop() procesa los paquetes entrantes y envía el PINGREQ del keep-alive.
3. Apaga el LED cuando han pasado `LED_DURACION` ms desde que se encendió.
4. Cada `interval` ms, controlado con millis(), lee la temperatura del SoC, monta el
JSON y lo publica. Si la publicación se completa, enciende el LED en aqua
(R:0, G:255, B:255).

El envío y el LED se temporizan con millis() para no bloquear el bucle, de modo que
client.loop() se ejecuta continuamente.

### `esp32_mosquitto.cpp › void setup()`

Configuración inicial: monitor serie, LED, Wi-Fi y credenciales TLS.

Pasos, en orden:
1. Inicia el puerto serie y configura el LED RGB integrado.
2. Conecta el ESP32-S3 a la red Wi-Fi en modo estación (STA) y espera a obtener IP.
3. Carga en `net` el certificado de la CA (`CA_CERT`) para validar al broker.
4. Indica a `client` la dirección y el puerto del broker. La conexión no se abre aquí,
sino en loop() mediante client.connect().

### `esp32_mosquitto.cpp › void loop()`

Bucle principal: mantiene la conexión MQTT y publica la temperatura cada 4 s.

En cada vuelta:
1. Si no hay conexión, client.connect() realiza el handshake TCP, el handshake TLS
(con la validación del certificado) y el CONNECT de MQTT. Si falla, muestra
client.state() y espera 2 s antes de reintentar.
2. client.loop() procesa los paquetes entrantes y envía el PINGREQ del keep-alive.
3. Apaga el LED cuando han pasado `LED_DURACION` ms desde que se encendió.
4. Cada `interval` ms, controlado con millis(), lee la temperatura del SoC, monta el
JSON y lo publica. Si la publicación se completa, enciende el LED en naranja
(R:255, G:128, B:0).

El envío y el LED se temporizan con millis() para no bloquear el bucle, de modo que
client.loop() se ejecuta continuamente.

## Variables y constantes

### `esp32_iot_core.cpp › const char* ssid`

Nombre de la red Wi-Fi (SSID) del punto de acceso.

### `esp32_iot_core.cpp › const char* password`

Contraseña de la red Wi-Fi.

### `esp32_iot_core.cpp › const char* BROKER_IP`

Dirección del broker: endpoint de datos de AWS IoT Core para la cuenta y la región us-east-1.

Es un nombre DNS, no una IP: se resuelve al conectar. El sufijo `-ats` indica que su
certificado se valida con `AmazonRootCA1`.

### `esp32_iot_core.cpp › const int   BROKER_PORT`

Puerto estándar de MQTT sobre TLS (8883); en AWS IoT Core exige certificado de cliente.

### `esp32_iot_core.cpp › const char* CLIENT_ID`

Identificador del cliente MQTT. Debe ser único: AWS solo admite una sesión por ID.

### `esp32_iot_core.cpp › const char* TOPIC`

Topic MQTT en el que se publica la telemetría; la regla de IoT escucha este topic.

### `esp32_iot_core.cpp › const char* const CA_CERT`

Certificado raíz de Amazon (`AmazonRootCA1.pem`) en formato PEM.

Con él, el ESP32-S3 comprueba que el certificado del endpoint está firmado por Amazon
Trust Services y emitido para `BROKER_IP`. Se declara como raw string literal `R"(...)"`
para pegar el PEM tal cual.

### `esp32_iot_core.cpp › const char* const CLIENT_CERT`

Certificado del dispositivo (`xxx-certificate.pem.crt`), emitido por AWS al crear el Thing.

El ESP32-S3 lo presenta durante el handshake para identificarse ante AWS IoT Core. La
policy asociada a este certificado define qué acciones MQTT puede realizar.

### `esp32_iot_core.cpp › const char* const CLIENT_KEY`

Clave privada RSA del dispositivo (`xxx-private.pem.key`).

Nunca se envía: el ESP32-S3 la usa para firmar el handshake (CertificateVerify) y
demostrar que es el propietario de `CLIENT_CERT`.

### `esp32_iot_core.cpp › unsigned long lastSendTime`

Marca de tiempo (ms) para el temporizador no bloqueante de envío MQTT.

### `esp32_iot_core.cpp › const long interval`

Intervalo de transmisión entre envíos MQTT (4s).

### `esp32_iot_core.cpp › bool ledActivo`

Estado de activación del LED RGB.

### `esp32_iot_core.cpp › unsigned long ledTiempoInicio`

Marca de tiempo (ms) en la que se encendió el LED RGB.

### `esp32_iot_core.cpp › const unsigned long LED_DURACION`

Duración del encendido del LED RGB al publicar un paquete (ms).

### `esp32_iot_core.cpp › WiFiClientSecure net`

Canal TLS hacia el broker: socket TCP con TLS implementado con mbedTLS.

Durante la conexión valida el certificado de AWS con `CA_CERT`, presenta `CLIENT_CERT`,
firma el handshake con `CLIENT_KEY` y acuerda la clave de sesión; después cifra y descifra
todos los paquetes MQTT que envía y recibe `client`.

### `esp32_iot_core.cpp › PubSubClient client(net)`

Cliente MQTT que construye los paquetes (CONNECT, PUBLISH, PINGREQ) y los envía a través de `net`.

Recibe `net` por referencia en el constructor. PubSubClient trabaja con cualquier objeto
de tipo `Client`, por lo que no sabe que el canal está cifrado.

### `esp32_mosquitto.cpp › const char* ssid`

Nombre de la red Wi-Fi (SSID) del punto de acceso.

### `esp32_mosquitto.cpp › const char* password`

Contraseña de la red Wi-Fi.

### `esp32_mosquitto.cpp › const char* BROKER_IP`

Dirección del broker: IP elástica de la instancia EC2 donde corre Mosquitto.

### `esp32_mosquitto.cpp › const int BROKER_PORT`

Puerto estándar de MQTT sobre TLS (8883).

### `esp32_mosquitto.cpp › const char* CLIENT_ID`

Identificador del cliente MQTT. Debe ser único: el broker solo admite una sesión por ID.

### `esp32_mosquitto.cpp › const char* TOPIC`

Topic MQTT en el que se publica la telemetría.

### `esp32_mosquitto.cpp › const char* const CA_CERT`

Certificado raíz de la CA propia (`IoT-Root-CA`, fichero `ca.crt`) en formato PEM.

Con él, el ESP32-S3 comprueba que el certificado que presenta el broker está firmado
por esta CA y emitido para `BROKER_IP`. Se declara como raw string literal `R"(...)"`
para pegar el PEM tal cual, sin escapar caracteres ni saltos de línea.

### `esp32_mosquitto.cpp › unsigned long lastSendTime`

Marca de tiempo (ms) para el temporizador no bloqueante de envío MQTT.

### `esp32_mosquitto.cpp › const long interval`

Intervalo de transmisión entre envíos MQTT (4s).

### `esp32_mosquitto.cpp › bool ledActivo`

Estado de activación del LED RGB.

### `esp32_mosquitto.cpp › unsigned long ledTiempoInicio`

Marca de tiempo (ms) en la que se encendió el LED RGB.

### `esp32_mosquitto.cpp › const unsigned long LED_DURACION`

Duración del encendido del LED RGB al publicar un paquete (ms).

### `esp32_mosquitto.cpp › WiFiClientSecure net`

Canal TLS hacia el broker: socket TCP con TLS implementado con mbedTLS.

Durante la conexión valida el certificado del servidor con `CA_CERT` y acuerda la clave
de sesión; después cifra y descifra todos los paquetes MQTT que envía y recibe `client`.

### `esp32_mosquitto.cpp › PubSubClient client(net)`

Cliente MQTT que construye los paquetes (CONNECT, PUBLISH, PINGREQ) y los envía a través de `net`.

Recibe `net` por referencia en el constructor. PubSubClient trabaja con cualquier objeto
de tipo `Client`, por lo que no sabe que el canal está cifrado.

---
*Documentación generada a partir de los comentarios Doxygen del código fuente.*
