# Telemetría IoT con ESP32-S3: del sensor a la nube

Proyecto de la asignatura **Desarrollo de aplicaciones IoT** (4.º del Grado en Ingeniería de Datos en Procesos Industriales, Universidad de Zaragoza).

El objetivo es conectar un microcontrolador ESP32-S3 a distintos servicios y protocolos, y entender qué implica cada uno en un entorno industrial: consumo de una API REST, envío ligero por CoAP y telemetría segura por MQTT hacia AWS, con almacenamiento y alertas en la nube, e inteligencia artificial ejecutada en la propia placa (TinyML).

```mermaid
flowchart LR
    ESP[ESP32-S3] -- HTTPS GET --> WAQI[API WAQI]
    ESP -- CoAP / UDP --> NR[Node-RED]
    ESP -- MQTT + mTLS --> IOT[AWS IoT Core]
    ESP -- MQTT + TLS --> MQ[Mosquitto en EC2]
    IOT --> L[AWS Lambda]
    L --> DB[(DynamoDB)]
    L --> SNS[Alertas SNS por email]
    ESP -.->|"Edge AI: solo el resultado"| IOT
    L --> IDB[(InfluxDB Cloud)]
```

## Fases

| Fase | Qué hace | Tecnologías |
|---|---|---|
| [01 · HTTPS / REST](01-https-waqi) | Consulta la calidad del aire de Zaragoza y extrae solo los indicadores necesarios del JSON | HTTPS, REST, ArduinoJson |
| [02 · CoAP](02-coap-node-red) | Envía la temperatura del chip a Node-RED y compara mensajes confirmables y no confirmables | CoAP, UDP, mDNS, Node-RED, Wireshark |
| [03 · MQTT + AWS](03-mqtt-aws) | Telemetría hacia AWS IoT Core (mTLS) y un broker Mosquitto propio (TLS), con almacenamiento y alertas | MQTT, TLS/mTLS, AWS IoT Core, EC2, Lambda, DynamoDB, SNS |
| [04 · Edge Computing / TinyML](04-edge-computing) | Red neuronal Int8 en el propio ESP32 que clasifica señales en 6 tipos (94,9 % de acierto, ~3,5 ms) con 3 tareas FreeRTOS en los dos núcleos; solo publica cuando cambia la clase | TensorFlow Lite Micro, FreeRTOS, MQTT + mTLS, Lambda, InfluxDB, SNS |
| 05 · Flujo completo *(en curso)* | Integración de todo el recorrido del dato | — |

## Decisiones comunes a todas las fases

- **Código no bloqueante:** sin `delay()`; todo se temporiza con `millis()` para que la placa siga atendiendo la red.
- **Feedback visual:** el LED RGB integrado indica con colores si cada envío o respuesta ha ido bien.
- **Documentación técnica** de cada fase, generada a partir de los comentarios Doxygen del código: [fase 1](docs/fase1-https-waqi.md) · [fase 2](docs/fase2-coap.md) · [fase 3](docs/fase3-mqtt-aws.md) · [fase 4](docs/fase4-edge-computing.md).

## Cómo ejecutarlo

1. Abre la carpeta de la fase en **VS Code con PlatformIO**.
2. En la carpeta `include/` de la fase, copia `secrets.example.h` como `secrets.h` y rellena tus credenciales (Wi-Fi, token de la API, certificados). `secrets.h` está en `.gitignore` y nunca se sube.
3. En la fase 3, elige el entorno `iot_core` o `mosquitto` en PlatformIO. En la fase 4, la Lambda lee `INFLUX_TOKEN` y `ARN_TEMA_SNS` de variables de entorno.
4. Compila y sube a la placa; la salida se ve en el monitor serie a 115200 baudios.

## Autor

**Javier Martín Labari** · Estudiante de Ingeniería de Datos · [LinkedIn](https://www.linkedin.com/in/javiermartinlb)
