/**
 * @file esp32_mosquitto.cpp
 * @brief Cliente MQTT sobre TLS que publica la temperatura del ESP32-S3 en un broker Mosquitto en Amazon EC2.
 * @author Javier Martín Labari
 * @date 2026
 *
 * @details Establece un canal TLS sobre el puerto 8883 con el broker Mosquitto alojado en una
 *          instancia EC2 y publica cada 4 s la temperatura interna del SoC en el topic
 *          `esp32/mosquitto`, en formato JSON.
 *
 *          La seguridad es TLS con autenticación del servidor: el ESP32-S3 valida el certificado
 *          del broker con la CA propia (`CA_CERT`) y todo el tráfico MQTT viaja cifrado. A diferencia
 *          del entorno de AWS IoT Core (mTLS), la placa no presenta certificado de cliente.
 *
 *          Cada publicación correcta se indica con un pulso de 100 ms del LED RGB en color naranja.
 *
 * @note Para que la validación del servidor funcione, el certificado `server.crt` de Mosquitto
 *       debe incluir la IP elástica de la EC2 (`x.x.x.x`) en su extensión
 *       Subject Alternative Name (SAN).
 *
 * @see esp32_iot_core.cpp para el entorno equivalente con AWS IoT Core y mTLS.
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


// --- 2. CONFIGURACIÓN ENTORNO MOSQUITTO (EC2) ------------------------------------------------------

/** @brief Dirección del broker: IP elástica de la instancia EC2 donde corre Mosquitto. */
const char* BROKER_IP = MOSQUITTO_HOST;

/** @brief Puerto estándar de MQTT sobre TLS (8883). */
const int BROKER_PORT = 8883;

/** @brief Identificador del cliente MQTT. Debe ser único: el broker solo admite una sesión por ID. */
const char* CLIENT_ID = "ESP32_Mosquitto";

/** @brief Topic MQTT en el que se publica la telemetría. */
const char* TOPIC = "esp32/mosquitto";

/**
 * @brief Certificado raíz de la CA propia (`IoT-Root-CA`, fichero `ca.crt`) en formato PEM.
 *
 * @details Con él, el ESP32-S3 comprueba que el certificado que presenta el broker está firmado
 *          por esta CA y emitido para `BROKER_IP`. Se declara como raw string literal `R"(...)"`
 *          para pegar el PEM tal cual, sin escapar caracteres ni saltos de línea.
 */
const char* const CA_CERT = MOSQUITTO_CA_CERT;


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
 * @details Durante la conexión valida el certificado del servidor con `CA_CERT` y acuerda la clave
 *          de sesión; después cifra y descifra todos los paquetes MQTT que envía y recibe `client`.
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
 * @brief Configuración inicial: monitor serie, LED, Wi-Fi y credenciales TLS.
 *
 * @details Pasos, en orden:
 *          1. Inicia el puerto serie y configura el LED RGB integrado.
 *          2. Conecta el ESP32-S3 a la red Wi-Fi en modo estación (STA) y espera a obtener IP.
 *          3. Carga en `net` el certificado de la CA (`CA_CERT`) para validar al broker.
 *          4. Indica a `client` la dirección y el puerto del broker. La conexión no se abre aquí,
 *             sino en loop() mediante client.connect().
 */
void setup() {
    Serial.begin(115200);
    delay(4000);

    // Inicialización del LED RGB integrado
    pinMode(RGB_BUILTIN, OUTPUT);

    // Conexión a la red Wi-Fi
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, password);

    Serial.print("[WiFi] Conectando a la red Wi-Fi: " + String(ssid));
    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }
    Serial.println("\n[WiFi] ¡Conectado! IP Placa: " + WiFi.localIP().toString());

    // Carga exclusiva del certificado CA (autenticación y cifrado unilateral TLS sobre puerto 8883)
    net.setCACert(CA_CERT);

    // Configuración del servidor Mosquitto (IP EC2 y puerto 8883 TLS)
    client.setServer(BROKER_IP, BROKER_PORT);
}


// --- 5. LOOP ----------------------------------------------------------------------------

/**
 * @brief Bucle principal: mantiene la conexión MQTT y publica la temperatura cada 4 s.
 *
 * @details En cada vuelta:
 *          1. Si no hay conexión, client.connect() realiza el handshake TCP, el handshake TLS
 *             (con la validación del certificado) y el CONNECT de MQTT. Si falla, muestra
 *             client.state() y espera 2 s antes de reintentar.
 *          2. client.loop() procesa los paquetes entrantes y envía el PINGREQ del keep-alive.
 *          3. Apaga el LED cuando han pasado `LED_DURACION` ms desde que se encendió.
 *          4. Cada `interval` ms, controlado con millis(), lee la temperatura del SoC, monta el
 *             JSON y lo publica. Si la publicación se completa, enciende el LED en naranja
 *             (R:255, G:128, B:0).
 *
 *          El envío y el LED se temporizan con millis() para no bloquear el bucle, de modo que
 *          client.loop() se ejecuta continuamente.
 */
void loop() {
    // 1. Reconexión y mantenimiento del socket MQTT seguro con Mosquitto
    if (!client.connected()) {
        Serial.print("[MQTT] Conectando al broker Mosquitto en EC2...");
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

        // Envío del paquete al broker Mosquitto. publish() devuelve true si el paquete se ha
        // escrito en el canal TLS (con QoS 0 el broker no envía confirmación).
        if (client.publish(TOPIC, payload.c_str())) {
            // Encendido del LED RGB en color Naranja (R: 255, G: 128, B: 0)
            rgbLedWrite(RGB_BUILTIN, 255, 128, 0);
            ledActivo = true;
            ledTiempoInicio = millis();
        } else {
            Serial.println("[MQTT] Error al publicar paquete en Mosquitto");
        }
    }
}
