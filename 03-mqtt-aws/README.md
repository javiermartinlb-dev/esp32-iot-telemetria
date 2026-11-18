# Fase 3 · Telemetría segura por MQTT hacia AWS

El ESP32-S3 envía su temperatura cada 4 segundos por **MQTT** a dos destinos en la nube, para comparar dos modelos de seguridad.

| | AWS IoT Core | Mosquitto en EC2 |
|---|---|---|
| Seguridad | **mTLS**: el servidor y la placa se autentican con certificados X.509 | **TLS unilateral**: la placa verifica el certificado del broker con la CA propia; no envía certificado de cliente |
| Puerto | 8883 | 8883 |
| Gestión | Servicio gestionado de AWS | Broker propio desplegado en una instancia EC2 |

## Procesamiento en la nube

En AWS IoT Core, cada mensaje dispara una **regla de IoT** que invoca una función **AWS Lambda** en Python que:

- guarda la lectura en una tabla **DynamoDB**;
- envía una alerta por email con **Amazon SNS** si la temperatura sale del rango definido (por debajo de 36,5 °C o por encima de 40 °C).

## Análisis de tráfico

Con **Wireshark** y **MQTT Explorer** se compararon los envíos en los puertos 1883 (sin cifrar), 8883 (TLS) y 8884, para ver qué información viaja en claro en cada caso y cuánto pesa el cifrado.

[Añade aquí tus capturas y conclusiones]

## Mejoras implementadas

- Envío y mantenimiento de la conexión MQTT sin bloqueos (`millis()`), para evitar desconexiones por keep-alive.
- Reconexión automática al broker si se pierde el enlace, sin reiniciar la placa.
- LED RGB por destino: aqua para AWS IoT Core y naranja para Mosquitto.

> Para que la verificación funcione, el certificado del broker debe estar firmado por la CA de `MOSQUITTO_CA_CERT` e incluir en su CN o SAN la IP o el dominio de `MOSQUITTO_HOST`. Si falla, el monitor serie muestra el motivo con `[TLS] Error ...`.

> Los certificados, la clave privada, el endpoint de AWS y la IP del servidor **no están en el repositorio**: van en `include/secrets.h` (ver `secrets.example.h`).
