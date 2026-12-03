/**
 * @file esp32_iot_core.cpp
 * @brief Cliente MQTT sobre mTLS que publica la temperatura del ESP32-S3 en AWS IoT Core.
 * @author Javier Martín Labari
 * @date 2026
 *
 * @details Establece una conexión TLS con autenticación mutua (mTLS) sobre el puerto 8883 con el
 *          endpoint de AWS IoT Core y publica cada 4 s la temperatura interna del SoC en el topic
 *          `esp32/thing`, en formato JSON.
 *
 *          El ESP32-S3 valida a AWS con `AmazonRootCA1` (`CA_CERT`) y se identifica ante AWS con el
 *          certificado (`CLIENT_CERT`) y la clave privada (`CLIENT_KEY`) del Thing.
 *
 *          Cada mensaje activa una regla de IoT que invoca la función AWS Lambda
 *          `procesamiento_en_lambda`, que guarda la lectura en Amazon DynamoDB y envía alertas de
 *          temperatura por Amazon SNS. Cada publicación correcta se indica con un pulso de 100 ms
 *          del LED RGB en color aqua.
 *
 * @see esp32_mosquitto.cpp para el entorno equivalente con Mosquitto y TLS.
 */

/**
 * @mainpage Arquitectura de Telemetría Dual: AWS IoT Core & Mosquitto EC2
 * 
 * @section desc_sec Descripción General
 * Este proyecto implementa una solución de telemetría IoT sobre el microcontrolador ESP32-S3, 
 * diseñada para capturar la temperatura interna del SoC y transmitirla de forma periódica (cada 4 s) 
 * hacia dos arquitecturas Cloud diferenciadas:
 * 
 * 1. **AWS IoT Core (servicio gestionado, mTLS):** canal mTLS sobre el puerto 8883 con verificación
 *    mutua de certificados X.509 (CA raíz de Amazon, certificado de cliente y clave privada RSA).
 * 2. **Amazon EC2 + Mosquitto (broker propio, TLS):** canal seguro TLS sobre el puerto 8883 
 *    con validación del certificado del servidor mediante la CA propia (`CA_CERT`), sin requerir
 *    certificados de cliente en la placa. El certificado del servidor incluye la IP elástica de la
 *    EC2 en su SAN.
 * 
 * @section mejoras_sec Mejoras e Implementaciones Destacadas
 * 
 * @par 1. Envío y LED temporizados sin bloquear el bucle
 *   La transmisión periódica (cada 4 s) y el apagado del LED (a los 100 ms) se controlan con
 *   temporizadores basados en `millis()` en lugar de `delay()`. Así `client.loop()` se ejecuta
 *   continuamente, atiende los paquetes entrantes y envía el keep-alive, lo que evita que el broker
 *   cierre la conexión por inactividad. Solo se usa `delay()` durante el arranque (espera del monitor
 *   serie y de la conexión Wi-Fi) y en la pausa de 2 s entre reintentos de conexión.
 *
 * @par 2. Reconexión automática
 *   El bucle principal comprueba en cada vuelta `client.connected()`. Si la conexión con el broker
 *   se ha perdido, la restablece automáticamente, sin reiniciar la placa.
 *
 * @par 3. Indicación del destino con el LED RGB
 *   Cada publicación correcta se indica con un pulso de 100 ms:
 *   - **Aqua (R:0, G:255, B:255):** publicación en **AWS IoT Core** (mTLS).
 *   - **Naranja (R:255, G:128, B:0):** publicación en **Mosquitto en EC2** (TLS).
 *
 * @par 4. Procesamiento serverless con AWS Lambda, DynamoDB y Amazon SNS
 *   En AWS IoT Core, una regla de IoT con la sentencia SQL `SELECT *` sobre el topic `esp32/thing`
 *   invoca por cada mensaje la función **AWS Lambda** `procesamiento_en_lambda` (Python, rol
 *   `LabRole`), que:
 *   - **Guarda la lectura** en la tabla NoSQL **Amazon DynamoDB** `TelemetriaESP32`.
 *   - **Envía alertas por correo** mediante **Amazon SNS** (`AlertaTemperatura`):
 *     - *Límite inferior:* si `temperatura < 36.5 °C`.
 *     - *Límite superior:* si `temperatura > 40.0 °C`.
 * 
 * @section ejemplo_sec Ejemplos de ejecución por el monitor serial
 * 
 * @subsection sub_iot Ejecución con AWS IoT Core (mTLS)
 * @code{.text}
 * [WiFi] Conectando a la red Wi-Fi: iPhone de Javier...
 * [WiFi] ¡Conectado! IP Placa: 172.20.10.6
 * [MQTT] Conectando a AWS IoT Core... ¡Conectado!
 * Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/thing] -> {"temperatura": 38.30}
 * Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/thing] -> {"temperatura": 37.30}
 * @endcode
 * 
 * @subsection sub_mosq Ejecución con Mosquitto en EC2 (TLS)
 * @code{.text}
 * [WiFi] Conectando a la red Wi-Fi: iPhone de Javier...
 * [WiFi] ¡Conectado! IP Placa: 172.20.10.6
 * [MQTT] Conectando al broker Mosquitto en EC2... ¡Conectado!
 * Enviando MQTT PUBLISH a x.x.x.x [esp32/mosquitto] -> {"temperatura": 35.30}
 * Enviando MQTT PUBLISH a x.x.x.x [esp32/mosquitto] -> {"temperatura": 34.40}
 * @endcode
 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include "secrets.h"  // Credenciales locales (no se sube a GitHub; ver secrets.example.h)



// --- 1. CONFIGURACIÓN WI-FI ------------------------------------------------------------------------

/** @brief Nombre de la red Wi-Fi (SSID) del punto de acceso. */
const char* ssid = WIFI_SSID;

/** @brief Contraseña de la red Wi-Fi. */
const char* password = WIFI_PASSWORD;


// --- 2. CONFIGURACIÓN ENTORNO IOT_CORE --------------------------------------------------------------------

/**
 * @brief Dirección del broker: endpoint de datos de AWS IoT Core para la cuenta y la región us-east-1.
 *
 * @details Es un nombre DNS, no una IP: se resuelve al conectar. El sufijo `-ats` indica que su
 *          certificado se valida con `AmazonRootCA1`.
 */
const char* BROKER_IP = AWS_IOT_ENDPOINT;

/** @brief Puerto estándar de MQTT sobre TLS (8883); en AWS IoT Core exige certificado de cliente. */
const int   BROKER_PORT = 8883;

/** @brief Identificador del cliente MQTT. Debe ser único: AWS solo admite una sesión por ID. */
const char* CLIENT_ID = "ESP32_Thing";

/** @brief Topic MQTT en el que se publica la telemetría; la regla de IoT escucha este topic. */
const char* TOPIC = "esp32/thing";

/**
 * @brief Certificado raíz de Amazon (`AmazonRootCA1.pem`) en formato PEM.
 *
 * @details Con él, el ESP32-S3 comprueba que el certificado del endpoint está firmado por Amazon
 *          Trust Services y emitido para `BROKER_IP`. Se declara como raw string literal `R"(...)"`
 *          para pegar el PEM tal cual.
 */
const char* const CA_CERT = AWS_ROOT_CA;

/**
 * @brief Certificado del dispositivo (`xxx-certificate.pem.crt`), emitido por AWS al crear el Thing.
 *
 * @details El ESP32-S3 lo presenta durante el handshake para identificarse ante AWS IoT Core. La
 *          policy asociada a este certificado define qué acciones MQTT puede realizar.
 */
const char* const CLIENT_CERT = AWS_CLIENT_CERT;

/**
 * @brief Clave privada RSA del dispositivo (`xxx-private.pem.key`).
 *
 * @details Nunca se envía: el ESP32-S3 la usa para firmar el handshake (CertificateVerify) y
 *          demostrar que es el propietario de `CLIENT_CERT`.
 */
const char* const CLIENT_KEY = AWS_CLIENT_KEY;
  
// --- 3. VARIABLES GLOBALES ----------------------------------------------------------------------------

/** @brief Marca de tiempo (ms) para el temporizador no bloqueante de envío MQTT. */
unsigned long lastSendTime = 0;

/** @brief Intervalo de transmisión entre envíos MQTT (4s). */
const long interval = 4000;

/** @brief Estado de activación del LED RGB. */
bool ledActivo = false;

/** @brief Marca de tiempo (ms) en la que se encendió el LED RGB. */
unsigned long ledTiempoInicio = 0;

/** @brief Duración del encendido del LED RGB al publicar un paquete (ms). */
const unsigned long LED_DURACION = 100;

/**
 * @brief Canal TLS hacia el broker: socket TCP con TLS implementado con mbedTLS.
 *
 * @details Durante la conexión valida el certificado de AWS con `CA_CERT`, presenta `CLIENT_CERT`,
 *          firma el handshake con `CLIENT_KEY` y acuerda la clave de sesión; después cifra y descifra
 *          todos los paquetes MQTT que envía y recibe `client`.
 */
WiFiClientSecure net;

/**
 * @brief Cliente MQTT que construye los paquetes (CONNECT, PUBLISH, PINGREQ) y los envía a través de `net`.
 *
 * @details Recibe `net` por referencia en el constructor. PubSubClient trabaja con cualquier objeto
 *          de tipo `Client`, por lo que no sabe que el canal está cifrado.
 */
PubSubClient client(net);


// --- 4. SETUP ----------------------------------------------------------------------------

/**
 * @brief Configuración inicial: monitor serie, LED, Wi-Fi y credenciales mTLS.
 *
 * @details Pasos, en orden:
 *          1. Inicia el puerto serie y configura el LED RGB integrado.
 *          2. Conecta el ESP32-S3 a la red Wi-Fi en modo estación (STA) y espera a obtener IP.
 *          3. Carga en `net` las credenciales mTLS: la CA de Amazon para validar al servidor, y el
 *             certificado y la clave privada del Thing para identificarse ante AWS.
 *          4. Indica a `client` el endpoint y el puerto. La conexión no se abre aquí, sino en
 *             loop() mediante client.connect().
 */
void setup() {
    Serial.begin(115200);
    delay(4000);

    // Inicialización del LED RGB integrado
    pinMode(RGB_BUILTIN, OUTPUT);

    // Inicialización de la conexión Wi-Fi en modo STA y espera de conexión
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, password);

    Serial.print("[WiFi] Conectando a la red Wi-Fi: " + String(ssid));
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\n[WiFi] ¡Conectado! IP Placa: " + WiFi.localIP().toString());
    
    // Carga de la cadena de certificados mTLS para AWS IoT Core
    net.setCACert(CA_CERT);
    net.setCertificate(CLIENT_CERT);
    net.setPrivateKey(CLIENT_KEY);

    // Configuración del servidor MQTT y puerto seguro
    client.setServer(BROKER_IP, BROKER_PORT);
}


// --- 5. LOOP ----------------------------------------------------------------------------

/**
 * @brief Bucle principal: mantiene la conexión MQTT y publica la temperatura cada 4 s.
 *
 * @details En cada vuelta:
 *          1. Si no hay conexión, client.connect() realiza el handshake TCP, el handshake mTLS y el
 *             CONNECT de MQTT. AWS comprueba el certificado y que la policy permita `iot:Connect`.
 *             Si falla, muestra client.state() y espera 2 s antes de reintentar.
 *          2. client.loop() procesa los paquetes entrantes y envía el PINGREQ del keep-alive.
 *          3. Apaga el LED cuando han pasado `LED_DURACION` ms desde que se encendió.
 *          4. Cada `interval` ms, controlado con millis(), lee la temperatura del SoC, monta el
 *             JSON y lo publica. Si la publicación se completa, enciende el LED en aqua
 *             (R:0, G:255, B:255).
 *
 *          El envío y el LED se temporizan con millis() para no bloquear el bucle, de modo que
 *          client.loop() se ejecuta continuamente.
 */
void loop() {
    // 1. Reconexión y mantenimiento del socket MQTT activo
    if (!client.connected()) {
        Serial.print("[MQTT] Conectando a AWS IoT Core...");
        if (client.connect(CLIENT_ID)) {
            Serial.println(" ¡Conectado!");
        } else {
            Serial.println(" Error (" + String(client.state()) + "), reintentando en 2s...");
            delay(2000);
            return;
        }
    }

    client.loop();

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

        Serial.print("Enviando MQTT PUBLISH a ");
        Serial.print(BROKER_IP);
        Serial.print(" [" + String(TOPIC) + "] -> ");
        Serial.println(payload);

        // Envío del paquete a AWS IoT Core. publish() devuelve true si el paquete se ha escrito
        // en el canal TLS (con QoS 0 el broker no envía confirmación).
        if (client.publish(TOPIC, payload.c_str())) {
            // Encendido del LED RGB en color Aqua (R: 0, G: 255, B: 255)
            rgbLedWrite(RGB_BUILTIN, 0, 255, 255);
            ledActivo = true;
            ledTiempoInicio = millis();
        } else {
            Serial.println("[MQTT] Error al publicar paquete en AWS IoT Core.");
        }
    }
}
