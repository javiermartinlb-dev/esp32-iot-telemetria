# Documentación del Proyecto: Cliente CoAP ESP32-S3

## Descripción General
Este sistema realiza la captura de telemetría de temperatura interna desde el microcontrolador
ESP32-S3 y la envía mediante el protocolo de la capa de aplicación **CoAP** (Constrained Application Protocol)
hacia un servidor de integración de datos **Node-RED**.

## Arquitectura del Sistema y Protocolos
- **Capa de Aplicación:** CoAP (Método POST, mensajes formateados en JSON).
- **Capa de Transporte:** UDP (User Datagram Protocol) a través del puerto `5683`.
- **Capa de Red:** IPv4 con resolución de nombres de dominio multicast mediante **mDNS**.
- **Control de Flujo:** Implementación no bloqueante utilizando temporización por `millis()`.

## Tipos de Mensajes CoAP
Se utilizan dos tipos de mensajes CoAP para la transmisión de datos, según la necesidad que plantee el cliente:
1. **COAP_CON (Confirmable):** Requiere acuse de recibo (`ACK`) de Node-RED. Al recibir el ACK se activa el callback
`callbackResponse()` y se notifica visualmente mediante un parpadeo del LED RGB integrado (azul).
2. **COAP_NONCON / COAP_NON (Non-Confirmable):** Mensajes que no requieren acuse de recibo. Al no utilizar paquetes ACK, las
comunicaciones son más ligeras y rápidas, pero no se garantiza la entrega de los datos.

## Ejemplos de Salida en Consola Serie

### Ejecución con Mensajes Confirmables (COAP_CON)
Primero podemos ver la salida del proceso de conexión Wi-Fi y resolución mDNS (4 primeras líneas)

En segundo lugar se muestra como se envía el mensaje CoAP por POST a Node-RED con la temperatura medida. Finalmente se ve
el callback activado por el paquete ACK de node-RED al recibir el mensaje. Se muestra la información del paquete recibido
(remitente, MID, código de respuesta y payload).

```text
....
[WiFi] ¡Conectado! IP Placa: 172.20.10.6
[mDNS] Buscando IP de ROG.local
[mDNS] ¡IP Servidor encontrada!: 172.20.10.2
Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 39.30}
[CoAP] ACK/Respuesta recibida del servidor Node-RED
  - Remitente:          172.20.10.2:5683
  - Message ID (MID):   62509
  - Código de Respuesta: 2.05 (Raw: 0x45)
  - Payload recibido:   {"temperatura": 39.30}
=====================================================

Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 40.30}
[CoAP] ACK/Respuesta recibida del servidor Node-RED
  - Remitente:          172.20.10.2:5683
  - Message ID (MID):   36047
  - Código de Respuesta: 2.05 (Raw: 0x45)
  - Payload recibido:   {"temperatura": 40.30}
=====================================================
```

### Ejecución con Mensajes No Confirmables (COAP_NONCON)
En este modo la placa transmite los paquetes UDP en ráfaga cada 4 segundos sin esperar respuesta del servidor.

```text
Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 36.30}
Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 36.30}
Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 38.30}
```

## Mejoras del Sistema

Se han integrado tres mejoras clave en el código para mejorar la robustez, flexibilidad y experiencia de usuario del programa:

**1. Resolución Dinámica por mDNS (ZeroConf)**

Sustituye la IP fija por una dinámica gracias a la librería `ESPmDNS`.h ; que resuelve automáticamente la dirección del servidor (`ROG`.local).
Esto permite adaptar el sistema a cualquier cambio de red local sin necesidad de que se modifique manualmente o recompilar el código.

**2. Desempaquetado y Análisis del ACK**

La función `callbackResponse(`) realiza una inspección profunda de la estructura `CoapPacket` recibida:
- Extrae el `Message` `ID` (MID) para la trazabilidad de la transacción (coincide con el ID del COAP enviado).
- Decodifica el código de respuesta CoAP mediante operaciones a nivel de bit (`code` >> 5 y `code` & 0x1F) obteniendo el formato estandarizado `Clase`.Detalle.
- Parsea el `Payload` en memoria de forma segura añadiendo un terminador nulo (`'\\0'`).

**3. Feedback Visual No Bloqueante**

El indicador luminoso (LED RGB azul) se gestiona mediante una máquina de estados basada en `millis(`) y la función nativa `rgbLedWrite(`).
Al eliminar el uso de `delay(`), la CPU no se detiene y `coap`.loop() mantiene la escucha continua del socket UDP sin pérdida de tramas.
Esto permite al usuario recibir confirmación visual inmediata de la recepción del ACK sin tener que prestar atención a la terminal serie.

## Archivos

**`main.cpp`**: Cliente CoAP sobre UDP para ESP32-S3 con resolución mDNS y telemetría no bloqueante. Este programa implementa un cliente CoAP sobre UDP que lee la temperatura interna del procesador del ESP32-S3 y la transmite periódicamente a un servidor Node-RED. La comunicación será capturada por wireshark para el análisis de sus bytes. Incorpora mejoras como IPs diámicas mediante mDNS y feedback visual no bloqueante mediante LED RGB interno al recibir paquetes ACK.

## Referencia de funciones

### `void callbackResponse(CoapPacket &packet, IPAddress ip, int port)`

Función Callback ejecutada de forma asíncrona al recibir un paquete ACK.
Esta función es invocadaoa por `coap.loop()` cuando llega un paquete ACK de respuesta del servidor node-RED
(solo en caso de la comunicación confirmable `COAP_CON`). Decodifica la cabecera CoAP, extrae el payload e
imprime los detalles por el puerto serie y activa el temporizador del LED.

Para decdificar el paquete se necesitan operaciones a nivel de bit (bitwise). El byte de código de respuesta CoAP se descompone
por bits para obtener el ormato estandarzado de la clase `Clase.Detalle` (RFC 7252). Se divide en 2 partes: la clase (3 bits
superiores) y el detalle (5 bits inferiores). Para ello se hace un desplazamiento de 5 bits a la derecha, aislando los 3 bits
superriores que corresponden a la clase; mientras para los 5 bits inferiores se realiza una operación AND con la máscara `0x1F`
(00011111 en binario) para obtener el detalle. Finalmente con `Serial.print()` se imprime el código de respuesta en formato
`Clase.Detalle` y su valor hexadecimal bruto. De esta manera se puede verificar la respuesta del servidor: 2.05 = Content
(operación realizada con éxito), 4.04 = Not Found(error).

Cabe notar como para extraer el payload, este viene dado en bytes puros en memoria con un número de longitud.
Para poder imprimirlo como cadena de caracteres con `Serial.println()`, se copia a un buffer temporal y se añade
un terminador nulo (`'\0'`) al final para detener la lectura.

- `packet`: Referencia al paquete CoAP decodificado recibido.
- `ip`: Dirección IP de origen del remitente (Servidor Node-RED).
- `port`: Puerto UDP de origen del remitente.

*Devuelve:* Void.

### `void setup()`

Configuración inicial del sistema (hardware y protocolos de red).
Inicializa la consola serie, establece la conexión Wi-Fi en modo cliente (STA),
arranca el mDNS local para resolver el hostname del servidor, configura
el pin del LED y registra los punteros del cliente CoAP.

*Devuelve:* Void.

### `void loop()`

Bucle principal de ejecución del firmware.
Abre la escucha de tramas UDP mediante `coap.loop()`,
desactiva el LED RGB tras expirar el temporizador de 100 ms y realiza el envío
de las lecturas de temperatura cada 4 segundos mediante `coap.send()`.

*Devuelve:* Void.

## Variables y constantes

### `const char* ssid`

Nombre de la red Wi-Fi (SSID) del punto de acceso.

### `const char* password`

Contraseña de la red Wi-Fi.

### `const char* pc_hostname`

Hostname para la resolución mDNS.

### `const int coap_port`

Puerto de destino estandarizado para la comunicación CoAP (RFC 7252).

### `IPAddress ipServidor`

Objeto para almacenar los 4 bytes de la dirección IP resuelta dinámicamente.

### `WiFiUDP udp`

Socket de transporte UDP nativo.

### `Coap coap(udp)`

Instancia del gestor de protocolo CoAP sobre la capa UDP.

### `unsigned long lastSendTime`

Marca de tiempo (ms) para el temporizador no bloqueante de envío de paquetes CoAP.

### `const long interval`

Intervalo de transmisión entre envío de paquetes CoAP (ms).

### `bool ledActivo`

Estado de activación del LED RGB.

### `unsigned long ledTiempoInicio`

Marca de tiempo (ms) en la que se encendió el LED RGB.

### `const unsigned long LED_DURACION`

Duración del endendido del LED RGB al recibir un ACK (ms).

---
*Documentación generada a partir de los comentarios Doxygen del código fuente.*
