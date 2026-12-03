# Fase 3 · Telemetría segura por MQTT hacia AWS

El ESP32-S3 envía su temperatura interna cada 4 segundos por **MQTT** a dos destinos en la nube, para comparar dos modelos de seguridad.

```mermaid
flowchart LR
    ESP[ESP32-S3] -- "MQTT + mTLS (8883)" --> IOT[AWS IoT Core]
    ESP -- "MQTT + TLS (8883)" --> MQ[Mosquitto en EC2]
    IOT -- "Regla SQL: SELECT * FROM 'esp32/thing'" --> L[AWS Lambda]
    L --> DB[(DynamoDB)]
    L -- "fuera de 36,5–40 °C" --> SNS[Alerta por email con SNS]
```

| | AWS IoT Core | Mosquitto en EC2 |
|---|---|---|
| Seguridad | **mTLS**: la placa valida a AWS con `AmazonRootCA1` y se identifica con su certificado X.509 y su clave privada | **TLS con autenticación del servidor**: la placa valida el certificado del broker con una CA propia; no presenta certificado de cliente |
| Puerto | 8883 | 8883 |
| Topic | `esp32/thing` | `esp32/mosquitto` |
| Gestión | Servicio gestionado de AWS | Broker propio en una instancia EC2 con IP elástica |
| LED RGB | Aqua | Naranja |

## 1. Broker Mosquitto en EC2

- Instancia EC2 con **IP elástica**, para que la dirección no cambie entre sesiones.
- **CA propia** (`IoT-Root-CA`) creada con OpenSSL, que firma el certificado del servidor y el de un cliente de pruebas.
- El certificado del servidor incluye la IP elástica en el **Subject Alternative Name (SAN)**. Sin eso, el ESP32 rechazaría la conexión, porque comprueba que el certificado se emitió para la dirección a la que se conecta.
- Tres *listeners* para comparar niveles de seguridad:

| Puerto | Seguridad |
|---|---|
| 1883 | Sin cifrar |
| 8883 | TLS (autenticación del servidor) |
| 8884 | mTLS (autenticación mutua) |

La placa usa `net.setCACert(CA_CERT)` y **no** `setInsecure()`: con `setInsecure()` el canal se cifra, pero se acepta cualquier certificado, así que cualquiera podría hacerse pasar por el servidor.

## 2. Análisis de tráfico (MQTT Explorer + Wireshark)

Se publicó el mismo mensaje desde MQTT Explorer por los tres puertos mientras se capturaba con Wireshark:

- **1883 (sin cifrar):** Wireshark descompone cada paquete MQTT (CONNECT, SUBSCRIBE, PUBLISH, DISCONNECT). El topic, el QoS y el contenido del mensaje se leen en texto plano.
- **8883 (TLS 1.3):** tras el handshake TLS, todo aparece como *Application Data* cifrado. Cada mensaje MQTT ocupa **22 bytes más** que en el 1883 (cabecera del registro TLS y etiqueta de autenticación). Por ejemplo, el PUBLISH pasa de 93 a 115 bytes. Quien capture el tráfico solo ve IPs, puertos, tamaños y tiempos.
- **8884 (mTLS):** el flujo MQTT ocupa lo mismo que en el 8883. La diferencia está en el handshake: el cliente envía su certificado y la prueba de posesión de la clave privada, y su paquete pasa de **192 a 2028 bytes**. En TLS 1.3 los certificados viajan cifrados, así que esa diferencia de tamaño es la señal visible del mTLS.

**Conclusión:** MQTT no aporta seguridad por sí mismo; depende de la capa de transporte. Pasar del 1883 al 8883 protege los datos, y pasar del 8883 al 8884 añade control de acceso por dispositivo. Para un broker expuesto a Internet, lo recomendable es mTLS.

## 3. AWS IoT Core + procesamiento serverless

1. **Thing** con certificado X.509 propio y una **policy** que permite `iot:Connect`, `Publish`, `Subscribe` y `Receive`.
2. **Regla de IoT** `SELECT * FROM 'esp32/thing'` que, por cada mensaje, invoca la función Lambda.
3. **AWS Lambda** ([`lambda/procesamiento_en_lambda.py`](lambda/procesamiento_en_lambda.py), Python):
   - guarda cada lectura en la tabla **DynamoDB** `TelemetriaESP32`, con id, fecha y temperatura;
   - envía una alerta por email con **Amazon SNS** si la temperatura baja de 36,5 °C o supera 40 °C.

## Mejoras implementadas

- **Código no bloqueante:** el envío cada 4 s y el apagado del LED a los 100 ms se controlan con `millis()`, así `client.loop()` atiende el *keep-alive* y el broker no cierra la conexión.
- **Reconexión automática** al broker si se pierde el enlace, sin reiniciar la placa.
- **Dos entornos de PlatformIO** (`iot_core` y `mosquitto`) que compilan cada uno su archivo con `build_src_filter`.

## Cómo ejecutarlo

1. En `include/`, copia `secrets.example.h` como `secrets.h` y rellena tu Wi-Fi, el endpoint de AWS IoT Core, los certificados y la IP de tu EC2.
2. En PlatformIO, elige el entorno `iot_core` o `mosquitto` y súbelo a la placa.
3. Para la Lambda, crea la variable de entorno `ARN_TEMA_SNS` con el ARN de tu topic de SNS.

> Los certificados, la clave privada, el endpoint de AWS, la IP del servidor y el ARN de SNS **no están en el repositorio**.

📄 Documentación técnica completa (funciones y variables): [docs/fase3-mqtt-aws.md](../docs/fase3-mqtt-aws.md)
