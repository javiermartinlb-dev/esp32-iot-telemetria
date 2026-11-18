/**
 * @file main.cpp
 * @brief Cliente CoAP sobre UDP para ESP32-S3 con resolución mDNS y telemetría no bloqueante.
 * @details Este programa implementa un cliente CoAP sobre UDP que lee la temperatura 
 *          interna del procesador del ESP32-S3 y la transmite periódicamente a un servidor Node-RED.
 *          La comunicación será capturada por wireshark para el análisis de sus bytes.
 *          Incorpora mejoras como IPs diámicas mediante mDNS y feedback visual no
 *          bloqueante mediante LED RGB interno al recibir paquetes ACK.
 * @author Javier Martín Labari
 * @date 2026
 */

/**
 * @mainpage Documentación del Proyecto: Cliente CoAP ESP32-S3
 *
 * @section sec_intro Descripción General
 * Este sistema realiza la captura de telemetría de temperatura interna desde el microcontrolador 
 * ESP32-S3 y la envía mediante el protocolo de la capa de aplicación **CoAP** (Constrained Application Protocol) 
 * hacia un servidor de integración de datos **Node-RED**.
 *
 * @section sec_arch Arquitectura del Sistema y Protocolos
 * - **Capa de Aplicación:** CoAP (Método POST, mensajes formateados en JSON).
 * - **Capa de Transporte:** UDP (User Datagram Protocol) a través del puerto `5683`.
 * - **Capa de Red:** IPv4 con resolución de nombres de dominio multicast mediante **mDNS**.
 * - **Control de Flujo:** Implementación no bloqueante utilizando temporización por `millis()`.
 *
 * @section sec_modes Tipos de Mensajes CoAP
 * Se utilizan dos tipos de mensajes CoAP para la transmisión de datos, según la necesidad que plantee el cliente:
 * 1. **COAP_CON (Confirmable):** Requiere acuse de recibo (`ACK`) de Node-RED. Al recibir el ACK se activa el callback 
 *    `callbackResponse()` y se notifica visualmente mediante un parpadeo del LED RGB integrado (azul).
 * 2. **COAP_NONCON / COAP_NON (Non-Confirmable):** Mensajes que no requieren acuse de recibo. Al no utilizar paquetes ACK, las
 *    comunicaciones son más ligeras y rápidas, pero no se garantiza la entrega de los datos.
 *
 * @section sec_output Ejemplos de Salida en Consola Serie
 *
 * @subsection sub_con Ejecución con Mensajes Confirmables (COAP_CON)
 * Primero podemos ver la salida del proceso de conexión Wi-Fi y resolución mDNS (4 primeras líneas)
 * 
 * En segundo lugar se muestra como se envía el mensaje CoAP por POST a Node-RED con la temperatura medida. Finalmente se ve
 * el callback activado por el paquete ACK de node-RED al recibir el mensaje. Se muestra la información del paquete recibido 
 * (remitente, MID, código de respuesta y payload).
 *
 * @code{.text}
 * ....
 * [WiFi] ¡Conectado! IP Placa: 172.20.10.6
 * [mDNS] Buscando IP de ROG.local
 * [mDNS] ¡IP Servidor encontrada!: 172.20.10.2
 * Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 39.30}
 * [CoAP] ACK/Respuesta recibida del servidor Node-RED
 *   - Remitente:          172.20.10.2:5683
 *   - Message ID (MID):   62509
 *   - Código de Respuesta: 2.05 (Raw: 0x45)
 *   - Payload recibido:   {"temperatura": 39.30}
 * =====================================================
 *
 * Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 40.30}
 * [CoAP] ACK/Respuesta recibida del servidor Node-RED
 *   - Remitente:          172.20.10.2:5683
 *   - Message ID (MID):   36047
 *   - Código de Respuesta: 2.05 (Raw: 0x45)
 *   - Payload recibido:   {"temperatura": 40.30}
 * =====================================================
 * @endcode
 *
 * @subsection sub_non Ejecución con Mensajes No Confirmables (COAP_NONCON)
 * En este modo la placa transmite los paquetes UDP en ráfaga cada 4 segundos sin esperar respuesta del servidor.
 *
 * @code{.text}
 * Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 36.30}
 * Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 36.30}
 * Enviando CoAP POST a 172.20.10.2 -> {"temperatura": 38.30}
 * @endcode
 * 
 * @section sec_improvements Mejoras del Sistema
 * 
 * Se han integrado tres mejoras clave en el código para mejorar la robustez, flexibilidad y experiencia de usuario del programa:
 *
 * @par 1. Resolución Dinámica por mDNS (ZeroConf)
 * Sustituye la IP fija por una dinámica gracias a la librería @c ESPmDNS.h ; que resuelve automáticamente la dirección del servidor (@c ROG.local).
 * Esto permite adaptar el sistema a cualquier cambio de red local sin necesidad de que se modifique manualmente o recompilar el código.
 *
 * @par 2. Desempaquetado y Análisis del ACK
 * La función @c callbackResponse() realiza una inspección profunda de la estructura @c CoapPacket recibida:
 * - Extrae el @c Message @c ID (MID) para la trazabilidad de la transacción (coincide con el ID del COAP enviado).
 * - Decodifica el código de respuesta CoAP mediante operaciones a nivel de bit (@c code >> 5 y @c code & 0x1F) obteniendo el formato estandarizado @c Clase.Detalle.
 * - Parsea el @c Payload en memoria de forma segura añadiendo un terminador nulo (@c '\\0').
 *
 * @par 3. Feedback Visual No Bloqueante
 * El indicador luminoso (LED RGB azul) se gestiona mediante una máquina de estados basada en @c millis() y la función nativa @c rgbLedWrite().
 * Al eliminar el uso de @c delay(), la CPU no se detiene y @c coap.loop() mantiene la escucha continua del socket UDP sin pérdida de tramas.
 * Esto permite al usuario recibir confirmación visual inmediata de la recepción del ACK sin tener que prestar atención a la terminal serie.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <coap-simple.h> //librería para CoAP
#include <ESPmDNS.h> //librería para mDNS
#include "secrets.h"  // Credenciales locales (no se sube a GitHub; ver secrets.example.h)


/** @brief Nombre de la red Wi-Fi (SSID) del punto de acceso. */
const char* ssid = WIFI_SSID;

/** @brief Contraseña de la red Wi-Fi. */
const char* password = WIFI_PASSWORD;

/** @brief Hostname para la resolución mDNS. */
const char* pc_hostname = "ROG.local";

/** @brief Puerto de destino estandarizado para la comunicación CoAP (RFC 7252). */
const int coap_port = 5683;

/** @brief Objeto para almacenar los 4 bytes de la dirección IP resuelta dinámicamente. */
IPAddress ipServidor;

/** @brief Socket de transporte UDP nativo. */
WiFiUDP udp;

/** @brief Instancia del gestor de protocolo CoAP sobre la capa UDP. */
Coap coap(udp);

/** @brief Marca de tiempo (ms) para el temporizador no bloqueante de envío de paquetes CoAP. */
unsigned long lastSendTime = 0;

/** @brief Intervalo de transmisión entre envío de paquetes CoAP (ms). */
const long interval = 4000;

/** @brief Estado de activación del LED RGB. */
bool ledActivo = false;

/** @brief Marca de tiempo (ms) en la que se encendió el LED RGB. */
unsigned long ledTiempoInicio = 0;

/** @brief Duración del endendido del LED RGB al recibir un ACK (ms). */
const unsigned long LED_DURACION = 100;

/**
 * @brief Función Callback ejecutada de forma asíncrona al recibir un paquete ACK.
 * @details Esta función es invocadaoa por `coap.loop()` cuando llega un paquete ACK de respuesta del servidor node-RED
 *          (solo en caso de la comunicación confirmable `COAP_CON`). Decodifica la cabecera CoAP, extrae el payload e 
 *          imprime los detalles por el puerto serie y activa el temporizador del LED.
 * 
 *          Para decdificar el paquete se necesitan operaciones a nivel de bit (bitwise). El byte de código de respuesta CoAP se descompone 
 *          por bits para obtener el ormato estandarzado de la clase `Clase.Detalle` (RFC 7252). Se divide en 2 partes: la clase (3 bits 
 *          superiores) y el detalle (5 bits inferiores). Para ello se hace un desplazamiento de 5 bits a la derecha, aislando los 3 bits 
 *          superriores que corresponden a la clase; mientras para los 5 bits inferiores se realiza una operación AND con la máscara `0x1F`
 *          (00011111 en binario) para obtener el detalle. Finalmente con `Serial.print()` se imprime el código de respuesta en formato
 *          `Clase.Detalle` y su valor hexadecimal bruto. De esta manera se puede verificar la respuesta del servidor: 2.05 = Content
 *          (operación realizada con éxito), 4.04 = Not Found(error).
 * 
 *          Cabe notar como para extraer el payload, este viene dado en bytes puros en memoria con un número de longitud. 
 *          Para poder imprimirlo como cadena de caracteres con `Serial.println()`, se copia a un buffer temporal y se añade 
 *          un terminador nulo (`'\0'`) al final para detener la lectura.
 *  
 * @param packet Referencia al paquete CoAP decodificado recibido.
 * @param ip Dirección IP de origen del remitente (Servidor Node-RED).
 * @param port Puerto UDP de origen del remitente.
 * @return Void.
 */
void callbackResponse(CoapPacket &packet, IPAddress ip, int port) {
    Serial.println("[CoAP] ACK/Respuesta recibida del servidor Node-RED");

    // 1. Trazabilidad de origen
    Serial.println("  - Remitente:          " + ip.toString() + ":" + String(port));

    // 2. Message ID (MID)
    Serial.println("  - Message ID (MID):   " + String(packet.messageid));

    // 3. Decodificación del código de respuesta CoAP (Clase.Detalle)
    int coapClass = packet.code >> 5;
    int coapDetail = packet.code & 0x1F;
    Serial.print("  - Código de Respuesta: ");
    Serial.print(coapClass);
    Serial.print(".");
    if (coapDetail < 10) Serial.print("0");
    Serial.print(coapDetail);
    Serial.println(" (Raw: 0x" + String(packet.code, HEX) + ")");

    // 4. Extracción y formateo del payload
    if (packet.payloadlen > 0) {
        char payloadStr[packet.payloadlen + 1];
        memcpy(payloadStr, packet.payload, packet.payloadlen);
        payloadStr[packet.payloadlen] = '\0'; //terminador nulo para frenar la lectura
        Serial.println("  - Payload recibido:   " + String(payloadStr));
    } else {
        Serial.println("  - Payload recibido:   (Sin contenido)");
    }
    Serial.println("=====================================================\n");

    // Feedback visual en azul (R=0, G=0, B=255) sin bloquear la ejecución
    rgbLedWrite(RGB_BUILTIN, 0, 0, 255); 
    ledActivo = true;
    ledTiempoInicio = millis();
}

/**
 * @brief Configuración inicial del sistema (hardware y protocolos de red).
 * @details Inicializa la consola serie, establece la conexión Wi-Fi en modo cliente (STA),
 *          arranca el mDNS local para resolver el hostname del servidor, configura
 *          el pin del LED y registra los punteros del cliente CoAP.
 * @return Void.
 */
void setup() {
    Serial.begin(115200);
    delay(4000); 

    // Inicialización de la conexión Wi-Fi en modo STA y espera de conexión
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, password);

    Serial.print("[WiFi] Conectando a la red Wi-Fi: " + String(ssid));
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\n[WiFi] ¡Conectado! IP Placa: " + WiFi.localIP().toString());

    // Inicialización del servicio mDNS
    MDNS.begin("esp32-s3");
    Serial.print("[mDNS] Buscando IP de " + String(pc_hostname));
    while (WiFi.hostByName(pc_hostname, ipServidor) != 1) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\n[mDNS] ¡IP Servidor encontrada!: " + ipServidor.toString());

    // Inicialización del LED RGB y arranque del cliente CoAP
    pinMode(RGB_BUILTIN, OUTPUT);
    coap.response(callbackResponse);
    coap.start();
}

/**
 * @brief Bucle principal de ejecución del firmware.
 * @details Abre la escucha de tramas UDP mediante `coap.loop()`, 
 *          desactiva el LED RGB tras expirar el temporizador de 100 ms y realiza el envío 
 *          de las lecturas de temperatura cada 4 segundos mediante `coap.send()`.
 * @return Void.
 */
void loop() {
    // 1. Escucha continua del socket UDP entrante
    coap.loop();

    // 2. Apagado temporizado del LED RGB (No bloqueante)
    if (ledActivo && (millis() - ledTiempoInicio >= LED_DURACION)) {
        rgbLedWrite(RGB_BUILTIN, 0, 0, 0); 
        ledActivo = false; 
    }

    // 3. Tarea periódica de transmisión de datos (No bloqueante)
    unsigned long currentMillis = millis();
    if (currentMillis - lastSendTime >= interval) {
        lastSendTime = currentMillis;

        // Captura de temperatura del sensor térmico interno de la ESP32-S3
        float temperatura = temperatureRead();

        // Formateo del payload JSON
        String payload = "{\"temperatura\": " + String(temperatura, 2) + "}";

        Serial.print("Enviando CoAP POST a ");
        Serial.print(ipServidor);
        Serial.print(" -> ");
        Serial.println(payload);

        //Elegir 'COAP_CON'(son confirmación) o 'COAP_NONCON'(sin confirmación) según la necesidad de confirmación de entrega.
        coap.send(
            ipServidor,                 // Dirección IP de destino resuelta por mDNS
            coap_port,                  // Puerto UDP (5683)
            "temperatura",              // Uri-Path de Node-RED
            COAP_NONCON,                   // COAP_CON / COAP_NONCON
            COAP_POST,                  // Método CoAP (POST)
            NULL,                       // Token
            0,                          // Longitud del Token
            (uint8_t*)payload.c_str(),  // Puntero al payload
            payload.length()            // Longitud del payload
        );
    }
}