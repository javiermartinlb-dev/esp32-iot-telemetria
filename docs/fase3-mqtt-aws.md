# Arquitectura de Telemetría Dual: AWS IoT Core & Mosquitto EC2

## Descripción General
Este proyecto implementa una solución de telemetría IoT sobre el microcontrolador ESP32-S3,
diseñada para capturar la temperatura interna del SoC y transmitirla de forma periódica (cada 4 s)
hacia dos arquitecturas Cloud diferenciadas:

1. **AWS IoT Core (Producción Cifrada mTLS):** Canal mTLS sobre el puerto 8883 con verificación
mutua de certificados X.509 (CA Raíz de Amazon, Certificado de Cliente y Clave Privada RSA).
2. **Amazon EC2 + Mosquitto (Servidor Propietario TLS):** Canal seguro TLS sobre el puerto 8883
autenticado únicamente mediante el certificado del servidor (`CA_CERT_MOSQUITTO`), sin requerir
certificados de cliente en la placa.

## Mejoras e Implementaciones Destacadas

**1. Control no bloqueante de conexión y envío de mensajes**

Tanto la transmisión periódica de paquetes como la verificación pasiva de la pila MQTT se
gestionan mediante temporizadores no bloqueantes basados en `millis()`. Esto elimina por completo
el uso de funciones bloqueantes como `delay()`, permitiendo que la rutina `client.loop()` se
ejecute continuamente para mantener el socket de red activo y prevenir desconexiones por *keep-alive*.

**2. Reconexión automática ante pérdidas de enlace**

Detección pasiva en el bucle principal que reintenta la asociación con el broker MQTT
sin bloquear el flujo principal de ejecución ni requerir reinicios por hardware.

**3. Visualización RGB por entorno (No bloqueante)**

Identificación visual en placa del destino de cada transmisión con un pulso luminoso de 100 ms:
- **Color Aqua (R:0, G:255, B:255):** Transmisión exitosa hacia **AWS IoT Core** (mTLS completo).
- **Color Naranja (R:255, G:128, B:0):** Transmisión exitosa hacia **Mosquitto en EC2** (TLS cifrado unilateral).

**4. Procesamiento Serverless con AWS Lambda, DynamoDB y Amazon SNS**

En el entorno de AWS IoT Core, los mensajes entrantes disparan una Regla de IoT que invoca una
función **AWS Lambda** de python que realiza las siguientes acciones:
- **Registro en base de datos :** Almacenamiento automático de la telemetría en la tabla NoSQL **Amazon DynamoDB** (`TelemetriaESP32`).
- **Alertas a Tiempo Real:** Envío de notificaciones por correo electrónico mediante **Amazon SNS** (`AlertaTemperatura`):
- *Sobreenfriamiento / Límite Inferior:* Si `temperatura < 36.5 °C`.
- *Sobrecalentamiento / Límite Superior:* Si `temperatura > 40.0 °C`.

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

**`esp32_iot_core.cpp`**: Cliente MQTT mTLS para la integración con AWS IoT Core sobre el SoC ESP32-S3. Este módulo establece una conexión TLS mutuamente autenticada (mTLS) sobre el puerto 8883 hacia AWS IoT Core mediante la cadena completa de certificados X.509 (CA, certificado de cliente y clave privada RSA). La telemetría capturada por el ESP32-S3 y publicada en el tema `esp32/thing` activa una Regla de IoT que invoca una función AWS Lambda (`procesamiento_en_lambda`), encargada de guardar las lecturas en Amazon DynamoDB y gestionar alertas de temperatura vía Amazon SNS.

**`esp32_mosquitto.cpp`**: Cliente MQTT TLS para la integración con broker Mosquitto en Amazon EC2. Este módulo establece un canal seguro cifrado TLS sobre el puerto 8883 contra un broker Mosquitto alojado en una instancia EC2 de AWS. A diferencia de la autenticación mutua (mTLS) empleada en AWS IoT Core, esta implementación realiza cifrado y verificación unilateral del servidor mediante el certificado de Autoridad Certificadora (`CA_CERT`), prescindiendo del envío de certificados de cliente desde el ESP32-S3.

## Referencia de funciones

### `esp32_iot_core.cpp › void setup()`

Configuración inicial de periféricos, red Wi-Fi y canal seguro mTLS.

Inicializa la comunicación Serie, activa el LED RGB integrado, conecta el ESP32-S3 a la
red Wi-Fi en modo Estación (STA) e instala las credenciales mTLS (CA, Certificado y Clave Privada)
en la pila de red antes de apuntar al endpoint de AWS IoT Core.

*Devuelve:* Void.

### `esp32_iot_core.cpp › void loop()`

Bucle principal de ejecución.

Gestiona de manera no bloqueante tres tareas esenciales:
1. Mantenimiento y reconexión del socket MQTT.
2. Temporización del apagado del LED RGB (después de 100 ms del envío).
3. Muestra de temperatura interna y transmisión periódica de paquetes JSON cada 4 segundos.

*Devuelve:* Void.

### `esp32_mosquitto.cpp › void setup()`

Configuración inicial de periféricos, conexión Wi-Fi y servidor Mosquitto TLS.

Inicializa la interfaz serie, configura el LED RGB integrado, establece la conexión
Wi-Fi en modo Estación (STA) e instala únicamente el certificado `CA_CERT`
para validar el servidor EC2 sobre el puerto 8883.

*Devuelve:* void

### `esp32_mosquitto.cpp › void loop()`

Bucle principal de ejecución del módulo Mosquitto TLS.

Realiza tres tareas clave de forma no bloqueante:
1. Gestión de la reconexión activa frente al broker Mosquitto en EC2 (puerto 8883).
2. Control temporizado del apagado del LED RGB (tras 100 ms).
3. Lectura de la temperatura interna del SoC y transmisión del paquete JSON con
retroalimentación visual en **Color Naranja** (R:255, G:128, B:0).

*Devuelve:* void

## Variables y constantes

### `esp32_iot_core.cpp › const char* ssid`

Nombre de la red Wi-Fi (SSID) del punto de acceso.

### `esp32_iot_core.cpp › const char* password`

Contraseña de la red Wi-Fi.

### `esp32_iot_core.cpp › const char* BROKER_IP`

Endpoint asignado en la consola de AWS IoT Core.

### `esp32_iot_core.cpp › const int   BROKER_PORT`

Puerto seguro oficial mTLS de AWS IoT Core (8883).

### `esp32_iot_core.cpp › const char* CLIENT_ID`

Identificador del cliente MQTT.

### `esp32_iot_core.cpp › const char* TOPIC`

Tema MQTT para la publicación de datos de telemetría.

### `esp32_iot_core.cpp › const char* const CA_CERT`

Certificado CA Raíz de Amazon (AmazonRootCA1.pem) en formato PEM string literal.
Permite al ESP32 autenticar el servidor de AWS IoT Core.

### `esp32_iot_core.cpp › const char* const CLIENT_CERT`

Certificado de cliente (xxx-certificate.pem.crt) emitido por AWS IoT Core.

### `esp32_iot_core.cpp › const char* const CLIENT_KEY`

Clave privada RSA del cliente (xxx-private.pem.key).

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

Crea el túnel de seguridad TLS para la comunicación con el broker MQTT

### `esp32_iot_core.cpp › PubSubClient client(net)`

Crea el cliente MQTT que se conectará al broker a través del túnel seguro TLS

### `esp32_mosquitto.cpp › const char* ssid`

Nombre de la red Wi-Fi (SSID) del punto de acceso.

### `esp32_mosquitto.cpp › const char* password`

Contraseña de la red Wi-Fi.

### `esp32_mosquitto.cpp › const char* BROKER_IP`

Dirección IP pública o nombre DNS de la instancia Amazon EC2.

### `esp32_mosquitto.cpp › const int BROKER_PORT`

Puerto seguro TLS de Mosquitto (8883).

### `esp32_mosquitto.cpp › const char* CLIENT_ID`

Identificador único del cliente MQTT para el broker Mosquitto.

### `esp32_mosquitto.cpp › const char* TOPIC`

Tópico MQTT para la publicación de datos hacia Mosquitto.

### `esp32_mosquitto.cpp › const char* const CA_CERT`

Certificado CA Raíz para validar la identidad de la instancia EC2 con Mosquitto.
Permite cifrar el canal en el puerto 8883 sin requerir certificado de cliente en la placa.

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

Crea el túnel de seguridad TLS para la comunicación con el broker MQTT

### `esp32_mosquitto.cpp › PubSubClient client(net)`

Crea el cliente MQTT que se conectará al broker a través del túnel seguro TLS

---
*Documentación generada a partir de los comentarios Doxygen del código fuente.*
