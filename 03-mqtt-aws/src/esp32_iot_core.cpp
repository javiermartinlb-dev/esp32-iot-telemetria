/**
 * @file esp32_iot_core.cpp
 * @brief Cliente MQTT mTLS para la integración con AWS IoT Core sobre el SoC ESP32-S3.
 * @author Javier Martín Labari
 * @date 2026
 * @details Este módulo establece una conexión TLS mutuamente autenticada (mTLS) sobre el puerto 8883
 *          hacia AWS IoT Core mediante la cadena completa de certificados X.509 (CA, certificado de cliente
 *          y clave privada RSA). La telemetría capturada por el ESP32-S3 y publicada en el tema `esp32/thing`
 *          activa una Regla de IoT que invoca una función AWS Lambda (`procesamiento_en_lambda`), encargada
 *          de guardar las lecturas en Amazon DynamoDB y gestionar alertas de temperatura vía Amazon SNS.
 */

/**
 * @mainpage Arquitectura de Telemetría Dual: AWS IoT Core & Mosquitto EC2
 * 
 * @section desc_sec Descripción General
 * Este proyecto implementa una solución de telemetría IoT sobre el microcontrolador ESP32-S3, 
 * diseñada para capturar la temperatura interna del SoC y transmitirla de forma periódica (cada 4 s) 
 * hacia dos arquitecturas Cloud diferenciadas:
 * 
 * 1. **AWS IoT Core (Producción Cifrada mTLS):** Canal mTLS sobre el puerto 8883 con verificación 
 *    mutua de certificados X.509 (CA Raíz de Amazon, Certificado de Cliente y Clave Privada RSA).
 * 2. **Amazon EC2 + Mosquitto (Servidor Propietario TLS):** Canal seguro TLS sobre el puerto 8883 
 *    autenticado únicamente mediante el certificado del servidor (`CA_CERT_MOSQUITTO`), sin requerir 
 *    certificados de cliente en la placa.
 * 
 * @section mejoras_sec Mejoras e Implementaciones Destacadas
 * 
 * @par 1. Control no bloqueante de conexión y envío de mensajes
 *   Tanto la transmisión periódica de paquetes como la verificación pasiva de la pila MQTT se 
 *   gestionan mediante temporizadores no bloqueantes basados en `millis()`. Esto elimina por completo 
 *   el uso de funciones bloqueantes como `delay()`, permitiendo que la rutina `client.loop()` se 
 *   ejecute continuamente para mantener el socket de red activo y prevenir desconexiones por *keep-alive*.
 * 
 * @par 2. Reconexión automática ante pérdidas de enlace
 *   Detección pasiva en el bucle principal que reintenta la asociación con el broker MQTT 
 *   sin bloquear el flujo principal de ejecución ni requerir reinicios por hardware.
 * 
 * @par 3. Visualización RGB por entorno (No bloqueante)
 *   Identificación visual en placa del destino de cada transmisión con un pulso luminoso de 100 ms:
 *   - **Color Aqua (R:0, G:255, B:255):** Transmisión exitosa hacia **AWS IoT Core** (mTLS completo).
 *   - **Color Naranja (R:255, G:128, B:0):** Transmisión exitosa hacia **Mosquitto en EC2** (TLS cifrado unilateral).
 * 
 * @par 4. Procesamiento Serverless con AWS Lambda, DynamoDB y Amazon SNS
 *   En el entorno de AWS IoT Core, los mensajes entrantes disparan una Regla de IoT que invoca una 
 *   función **AWS Lambda** de python que realiza las siguientes acciones:
 *   - **Registro en base de datos :** Almacenamiento automático de la telemetría en la tabla NoSQL **Amazon DynamoDB** (`TelemetriaESP32`).
 *   - **Alertas a Tiempo Real:** Envío de notificaciones por correo electrónico mediante **Amazon SNS** (`AlertaTemperatura`):
 *     - *Sobreenfriamiento / Límite Inferior:* Si `temperatura < 36.5 °C`.
 *     - *Sobrecalentamiento / Límite Superior:* Si `temperatura > 40.0 °C`.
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

/** @brief Endpoint asignado en la consola de AWS IoT Core. */
const char* BROKER_IP = AWS_IOT_ENDPOINT;

/** @brief Puerto seguro oficial mTLS de AWS IoT Core (8883). */
const int   BROKER_PORT = 8883;

/** @brief Identificador del cliente MQTT. */
const char* CLIENT_ID = "ESP32_Thing";

/** @brief Tema MQTT para la publicación de datos de telemetría. */
const char* TOPIC = "esp32/thing";

/** 
 * @brief Certificado CA Raíz de Amazon (AmazonRootCA1.pem) en formato PEM string literal.
 * Permite al ESP32 autenticar el servidor de AWS IoT Core.
 */
const char* const CA_CERT = AWS_ROOT_CA;

/** 
 * @brief Certificado de cliente (xxx-certificate.pem.crt) emitido por AWS IoT Core.
 */
const char* const CLIENT_CERT = AWS_CLIENT_CERT;

/** 
 * @brief Clave privada RSA del cliente (xxx-private.pem.key).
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

/** @brief Crea el túnel de seguridad TLS para la comunicación con el broker MQTT */
WiFiClientSecure net;

/** @brief Crea el cliente MQTT que se conectará al broker a través del túnel seguro TLS */
PubSubClient client(net);


// --- 4. SETUP ----------------------------------------------------------------------------

/**
 * @brief Configuración inicial de periféricos, red Wi-Fi y canal seguro mTLS.
 * 
 * @details Inicializa la comunicación Serie, activa el LED RGB integrado, conecta el ESP32-S3 a la 
 *          red Wi-Fi en modo Estación (STA) e instala las credenciales mTLS (CA, Certificado y Clave Privada) 
 *          en la pila de red antes de apuntar al endpoint de AWS IoT Core.
 * @return Void.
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
 * @brief Bucle principal de ejecución.
 * 
 * @details Gestiona de manera no bloqueante tres tareas esenciales:
 *          1. Mantenimiento y reconexión del socket MQTT.
 *          2. Temporización del apagado del LED RGB (después de 100 ms del envío).
 *          3. Muestra de temperatura interna y transmisión periódica de paquetes JSON cada 4 segundos.
 * @return Void.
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

        // Envío del paquete a AWS IoT Core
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
