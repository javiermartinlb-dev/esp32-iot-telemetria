/**
 * @file main.cpp
 * @brief Cliente IoT en ESP32-S3 para recabado de datos sobre la calidad del aire en tiempo real de la API de "WAQI".
 * @details Este programa corre en la ESP32-S3: se conecta a la red Wi-Fi de mi iPhone (conexión hotspot) 
 *          para realizar peticiones HTTPS periódicas (cada 6 segundos) a la API de World Air Quality Index (WAQI). 
 *          Se procesa el JSON devuelto y se muestran los resultados formateados por la terminal.
 * @author JAVIER MARTÍN LABARI
 * @date 07/10/2026
 */

/**
 * @mainpage Proyecto IoT: Monitorización Ambiental REST/HTTPS (WAQI)
 * 
 * @section sec_intro Descripción General
 * Este sistema realiza la captura y monitorización en tiempo real de indicadores de calidad del aire desde 
 * el microcontrolador ESP32-S3 mediante el consumo del servicio Web RESTful de **WAQI** vía **HTTPS GET**.
 * 
 * @section sec_arch Arquitectura del Sistema y Protocolos
 * - **Capa de Aplicación:** HTTPS (Método GET, respuestas codificadas en formato JSON).
 * - **Capa de Seguridad / Transporte:** TLS/SSL sobre TCP (Puerto `443`) con derivación SSL (`setInsecure()`).
 * - **Capa de Red:** IPv4 a través de interfaz Wi-Fi en modo Estación (STA).
 * - **Procesamiento de Datos:** Deserialización y búsqueda por claves mediante **ArduinoJson v7**.
 * - **Control de Flujo:** Temporización asíncrona no bloqueante mediante la función `millis()`.
 * 
 * @section sec_output Ejemplos de Salida en Consola Serie
 * 
 * @code{.text}
 * --- INICIANDO PROGRAMA ---
 * [WiFi] Conectando al iPhone...
 * ...
 * [WiFi] ¡Conectado!
 * [WiFi] IP asignada: 172.20.10.6
 * 
 * [HTTP] Consultando API de WAQI...
 * 
 * ----------------- RESUMEN DE DATOS -----------------
 * "CIUDAD": Avda de Soria, Zaragoza, Spain
 * "AQI (air quality index)": 20
 * "NO2 (dióxido de nitrógeno) ": 14.2 ug/m3
 * "PM10 (partículas gruesas) ": 20.0 ug/m3
 * "TIMESTAMP": 2026-10-29 07:00:00
 * ----------------------------------------------------
 * @endcode
 * 
 * @section sec_improvements Mejoras del Sistema
 * 
 * @par 1. Optimización HTTPS (Mode Insecure)
 * La función @c client.setInsecure() desactiva la validación de certificados SSL de la CA, reduciendo el consumo de memoria RAM y acelerando la conexión.
 * 
 * @par 2. Deserialización Segura con Fallbacks
 * Se utiliza @c ArduinoJson con operadores OR (@c |) para asegurar valores por defecto en caso de ausencia de nodos en el JSON devuelto.
 * 
 * @par 3. Temporización No Bloqueante
 * Sustitución de @c delay() por control de ciclos basado en @c millis() para mantener la CPU libre entre peticiones.
 * 
 * @par 4. Monitorización por led RGB no bloqueante
 * Se implementa un indicador luminoso (LED RGB) con la función nativa @c rgbLedWrite() que parpadea al recibir la respuesta de la API, 
 * proporcionando feedback visual inmediato al usuario: en azul en caso de recibir correctamente la respuesta, en naranja en caso de error 
 * en la petición HTTP y en rojo en caso de error en el parseo del JSON.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include "secrets.h"  // Credenciales locales (no se sube a GitHub; ver secrets.example.h)


/** @brief Nombre de la red Wi-Fi (SSID) del iPhone (conexión hotspot). */
const char* ssid = WIFI_SSID;

/** @brief Contraseña de acceso a la red Wi-Fi. */
const char* password = WIFI_PASSWORD;

/**
 * @brief URL con el token de la API de WAQI.
 * @note Se utiliza el parámetro 'here' para aplicar geolocalización automática de la IP.
 */
const char* api_url = "https://api.waqi.info/feed/here/?token=" WAQI_TOKEN;

/** @brief Consultas periódicas a la API en milisegundos (cada 6sec). */
const unsigned long timerDelay = 6000; 

/** @brief Utilizada para el control no bloqueante. */
unsigned long lastTime = timerDelay;

/** @brief Estado de activación del LED RGB. */
bool ledActivo = false;

/** @brief Marca de tiempo (ms) en la que se encendió el LED RGB. */
unsigned long ledTiempoInicio = 0;

/** @brief Duración del encendido del LED RGB en milisegundos (0.1 segundos). */
const unsigned long LED_DURACION = 100;

/**
 * @brief Realiza una petición HTTPS GET a la API de WAQI y procesa la respuesta en formato JSON.
 * @details Verifica la conexión Wi-Fi activa, omite la validación del certificado SSL, 
 *          ejecuta la llamada HTTP GET y parsea la respuesta con fallbacks. Se imprime la respuesta y se activa un 
 *          parpadeo del LED RGB azul como feedback visual de que se ha realizado correctamente la petición.
 *          Si ocurre algún error en la petición o en el parseo, se notifica por consola y LED (naranja error HTTP, 
 *          rojo error JSON) y se finaliza la ejecución.
 * @return Void.
 */
void realizarPeticionAPI() {
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[WiFi] Sin conexión al iPhone");
    return;
  }

  Serial.println("\n[HTTP] Consultando API de WAQI...");
  
  // Creación del cliente 
  WiFiClientSecure client;
  client.setInsecure(); // Omitir verificación SSL

  HTTPClient http;
  http.begin(client, api_url); // Abrir la conexión HTTP
  
  int httpCode = http.GET(); // Ejecutar la petición HTTP GET

  // Control de error HTTP
  if (httpCode != HTTP_CODE_OK) {
    Serial.printf("[HTTP] Error en la petición, código: %d\n", httpCode);

    // Feedback visual en narnaja (R=255, G=128, B=0) sin bloquear la ejecución
    rgbLedWrite(RGB_BUILTIN, 255, 128, 0); 
    ledActivo = true;
    ledTiempoInicio = millis();

    http.end();
    return;
  }

  // http.getString() devuelve el cuerpo de la respuesta HTTP entero como string
  // deserializeJson() parsea el string JSON (texto plano) y lo almacena en un objeto JsonDocument
  // Se guarda el estado final de la operación en un objeto DeserializationError para que si no es OK, se notifique el error
  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, http.getString());

  // Control de error JSON
  if (error) {
    Serial.printf("[JSON] Error al parsear: %s\n", error.c_str()); // c_str() transforma el mensaje de error en formato string

    // Feedback visual en rojo (R=255, G=0, B=0) sin bloquear la ejecución
    rgbLedWrite(RGB_BUILTIN, 255, 0, 0); 
    ledActivo = true;
    ledTiempoInicio = millis();

    http.end();
    return;
  }

  /* 
  Extracción limpia de datos
  Este bloque de código combina dos funciones esenciales de la librería ArduinoJson: 
  navega por las claves anidadas del documento y aplica el operador de respaldo (fallback) | para 
  asignar un valor por defecto en caso de que la api devuelva valores nulos u omita parámetros.

  Para extraer cada dato que queremos, ya que la api devuevle el json entero, se navega por las claves anidadas
  del documento json hasta encontrar el valor deseado. Se aplica el operador de respaldo (fallback) | para asignar 
  un valor por defecto en caso de no encontrar las claves en el json.
  */
  const char* ciudad = doc["data"]["city"]["name"] | "Desconocida";
  int aqi            = doc["data"]["aqi"] | -1;
  float no2          = doc["data"]["iaqi"]["no2"]["v"] | 0.0;
  float pm10         = doc["data"]["iaqi"]["pm10"]["v"] | 0.0;
  const char* hora   = doc["data"]["time"]["s"] | "N/A";

  // Salida simplificada por terminal
  Serial.println("\n----------------- RESUMEN DE DATOS -----------------");
  Serial.printf("  \"CIUDAD\": %s\n", ciudad);                            // str
  Serial.printf("  \"AQI (air quality index)\": %d\n", aqi);              // int con signo
  Serial.printf("  \"NO2 (dióxido de nitrógeno) \": %.1f ug/m3\n", no2);  // float 1 decimal
  Serial.printf("  \"PM10 (partículas gruesas) \": %.1f ug/m3\n", pm10);  // float 1 decimal
  Serial.printf("  \"TIMESTAMP\": %s\n", hora);                           // str
  Serial.println("----------------------------------------------------");

  // Feedback visual en azul (R=0, G=0, B=255) sin bloquear la ejecución
  rgbLedWrite(RGB_BUILTIN, 0, 0, 255); 
  ledActivo = true;
  ledTiempoInicio = millis();

  http.end(); // Cerrar la conexión HTTP
}

/**
 * @brief Bucle inicial al arrancar la placa.
 * @details Inicializa el puerto serie a 115200 baudios, configura la interfaz Wi-Fi
 *          en modo Estación (STA) y bloquea la ejecución hasta establecer la conexión con el iPhone.
 * @return Void.
 */
void setup() {
  Serial.begin(115200);
  delay(3000);

  Serial.println("\n--- INICIANDO PROGRAMA ---");

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);

  Serial.println("[WiFi] Conectando al iPhone...");
  WiFi.begin(ssid, password);

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  pinMode(RGB_BUILTIN, OUTPUT);

  Serial.println("\n[WiFi] ¡Conectado!");
  Serial.print("[WiFi] IP asignada: ");
  Serial.println(WiFi.localIP());
}

/**
 * @brief Bucle principal de ejecución del programa.
 * @details Evalúa periódicamente el tiempo transcurrido mediante la función millis() sin bloquear
 *          el procesamiento, invocando a @ref realizarPeticionAPI() cada vez que se supera @ref timerDelay.
 *          También implementa el apagado del led RGB tras un tiempo de encendido definido por @ref LED_DURACION (100ms).
 * @return Void.
 */
void loop() {
  if ((millis() - lastTime) >= timerDelay) {
    realizarPeticionAPI();
    lastTime = millis();
  }
  // Apagado temporizado del LED RGB (No bloqueante)
  if (ledActivo && (millis() - ledTiempoInicio >= LED_DURACION)) {
      rgbLedWrite(RGB_BUILTIN, 0, 0, 0); 
      ledActivo = false; 
  }
}