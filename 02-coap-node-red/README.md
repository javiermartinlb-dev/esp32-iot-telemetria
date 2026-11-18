# Fase 2 · Telemetría por CoAP hacia Node-RED

El ESP32-S3 mide su temperatura interna y la envía por **CoAP** (método POST, payload JSON) a un servidor **Node-RED**.

## Lo interesante

CoAP es un protocolo pensado para dispositivos con pocos recursos. Permite dos tipos de mensaje:

- **CON (confirmable):** el servidor responde con un ACK. Hay garantía de entrega, a cambio de más tráfico.
- **NON (no confirmable):** no hay ACK. Es más ligero y rápido, pero no garantiza la entrega.

Con **Wireshark** se capturaron ambos casos para comparar el tamaño y el número de paquetes y valorar cuándo conviene cada uno en la industria. Por ejemplo, NON para lecturas frecuentes de sensores, donde perder una no importa, y CON para alarmas u órdenes críticas.

[Añade aquí tus capturas de Wireshark y la conclusión con datos: tamaño de cada paquete, nº de paquetes por envío...]

## Arquitectura

- **Aplicación:** CoAP (POST, JSON)
- **Transporte:** UDP, puerto 5683
- **Red:** IPv4 con resolución del servidor por mDNS

## Mejoras implementadas

- **mDNS:** el servidor se encuentra por nombre, sin IP fija, así que funciona en cualquier red local sin recompilar.
- **Análisis del ACK:** se extrae el Message ID (MID) para la trazabilidad y se decodifica el código de respuesta con operaciones de bits (`code >> 5`, `code & 0x1F`) para mostrarlo en formato Clase.Detalle.
- **LED RGB no bloqueante:** parpadea en azul al recibir el ACK sin detener la escucha del socket UDP.
