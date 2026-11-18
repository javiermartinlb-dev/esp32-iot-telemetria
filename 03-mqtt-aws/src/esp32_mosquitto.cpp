/**
 * @file esp32_mosquitto.cpp
 * @brief Cliente MQTT TLS para la integración con broker Mosquitto en Amazon EC2.
 * @author Javier Martín Labari
 * @date 2026
 * 
 * @details Este módulo establece un canal seguro cifrado TLS sobre el puerto 8883 contra un broker 
 *          Mosquitto alojado en una instancia EC2 de AWS. A diferencia de la autenticación mutua (mTLS) 
 *          empleada en AWS IoT Core, esta implementación realiza cifrado y verificación unilateral 
 *          del servidor mediante el certificado de Autoridad Certificadora (`CA_CERT`), 
 *          prescindiendo del envío de certificados de cliente desde el ESP32-S3.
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

/** @brief Dirección IP pública o nombre DNS de la instancia Amazon EC2. */
const char* BROKER_IP = MOSQUITTO_HOST;

/** @brief Puerto seguro TLS de Mosquitto (8883). */
const int BROKER_PORT = 8883;

/** @brief Identificador único del cliente MQTT para el broker Mosquitto. */
const char* CLIENT_ID = "ESP32_Mosquitto";

/** @brief Tópico MQTT para la publicación de datos hacia Mosquitto. */
const char* TOPIC = "esp32/mosquitto";

/** 
 * @brief Certificado CA Raíz para validar la identidad de la instancia EC2 con Mosquitto.
 * Permite cifrar el canal en el puerto 8883 sin requerir certificado de cliente en la placa.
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

/** @brief Crea el túnel de seguridad TLS para la comunicación con el broker MQTT */
WiFiClientSecure net;

/** @brief Crea el cliente MQTT que se conectará al broker a través del túnel seguro TLS */
PubSubClient client(net);


// --- 4. SETUP ----------------------------------------------------------------------------

/**
 * @brief Configuración inicial de periféricos, conexión Wi-Fi y servidor Mosquitto TLS.
 * 
 * @details Inicializa la interfaz serie, configura el LED RGB integrado, establece la conexión 
 *          Wi-Fi en modo Estación (STA) e instala únicamente el certificado `CA_CERT` 
 *          para validar el servidor EC2 sobre el puerto 8883.
 * @return void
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

    // Carga exclusiva del certificado CA (autenticación y cifrado unilateral TLS sobre puerto 8883).
    // La placa solo acepta el broker si su certificado está firmado por esta CA y si su CN/SAN
    // coincide con BROKER_IP. Sin certificados de cliente: la diferencia frente al mTLS de AWS IoT Core.
    net.setCACert(CA_CERT);

    // Configuración del servidor Mosquitto (IP EC2 y puerto 8883 TLS)
    client.setServer(BROKER_IP, BROKER_PORT);
}


// --- 5. LOOP ----------------------------------------------------------------------------

/**
 * @brief Bucle principal de ejecución del módulo Mosquitto TLS.
 * 
 * @details Realiza tres tareas clave de forma no bloqueante:
 *          1. Gestión de la reconexión activa frente al broker Mosquitto en EC2 (puerto 8883).
 *          2. Control temporizado del apagado del LED RGB (tras 100 ms).
 *          3. Lectura de la temperatura interna del SoC y transmisión del paquete JSON con 
 *             retroalimentación visual en **Color Naranja** (R:255, G:128, B:0).
 * @return void
 */
void loop() {
    // 1. Reconexión y mantenimiento del socket MQTT seguro con Mosquitto
    if (!client.connected()) {
        Serial.print("[MQTT] Conectando al broker Mosquitto en EC2...");
        if (client.connect(CLIENT_ID)) {
            Serial.println(" ¡Conectado!");
        } else {
            Serial.println(" Error (" + String(client.state()) + "), reintentando en 2s...");

            // Diagnóstico TLS: indica si el fallo viene de la verificación del certificado del servidor
            char tlsError[128];
            int codigoTLS = net.lastError(tlsError, sizeof(tlsError));
            if (codigoTLS != 0) {
                Serial.printf("[TLS] Error %d: %s\n", codigoTLS, tlsError);
            }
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

        // Envío del paquete al broker Mosquitto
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
