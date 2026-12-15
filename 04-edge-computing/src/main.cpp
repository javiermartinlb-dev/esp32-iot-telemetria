/**
 * @file main.cpp
 * @brief Clasificación de señales con TinyML (Edge Computing) en el ESP32-S3 Dual-Core.
 * @author Javier Martín Labari
 * @date 2026
 * @details El ESP32-S3 lee una señal analógica por el GPIO 4 a 1 kHz, la agrupa en ventanas de 128 muestras
 *          y la clasifica en la propia placa con una red neuronal MLP de TensorFlow Lite (Seno, Cuadrada,
 *          Triangular, Rampa, Ruido u Onda con ruido). Solo el resultado se publica en formato JSON en el tema
 *          `esp32/edge` de AWS IoT Core, donde una Regla de IoT invoca una función AWS Lambda que lo guarda
 *          en InfluxDB Cloud y envía alertas por correo con Amazon SNS. Un pulsador permite cambiar entre un
 *          modo de prueba con señales generadas por la propia placa y el modo laboratorio con la señal real.
 */

/**
 * @mainpage Edge Computing con TinyML en ESP32-S3: Clasificación de Señales y Ruido
 *
 * @section desc_sec Descripción General
 * En el proyecto IoT III la placa enviaba los datos a la nube y era AWS Lambda quien los procesaba. En este
 * proyecto el procesamiento se hace en el borde (Edge Computing): el ESP32-S3 recibe 1000 muestras por segundo,
 * las clasifica él mismo con una red neuronal y solo envía a la nube el resultado.
 *
 * El trabajo se reparte entre los dos núcleos mediante tres tareas de FreeRTOS comunicadas por dos colas:
 *
 * 1. **CORE 0 - TaskSampling (prioridad 2):** lee el ADC (GPIO 4) a 1 kHz y forma ventanas de 128 muestras.
 * 2. **CORE 1 - TaskInference (prioridad 1):** ejecuta la red neuronal sobre cada ventana.
 * 3. **CORE 0 - TaskMQTT (prioridad 1):** publica los resultados en AWS IoT Core.
 *
 * @section mejoras_sec Mejoras e Implementaciones Destacadas
 *
 * @par 1. Arquitectura multinúcleo con FreeRTOS
 *   El `loop()` del proyecto IoT III se sustituye por tres tareas ancladas a núcleo (`xTaskCreatePinnedToCore`)
 *   que se pasan los datos mediante colas (`signalQueue`, 2 ventanas, y `mqttQueue`, 5 resultados). Así el
 *   muestreo no se detiene mientras se ejecuta la red neuronal o se envían mensajes. Los envíos a las colas no
 *   esperan: si una cola está llena se avisa por el monitor serie, y en `mqttQueue` el cambio de clase se
 *   reintenta con la siguiente ventana para no perderlo.
 *
 * @par 2. Inferencia TinyML en el borde
 *   Red neuronal MLP (3 capas de 100 neuronas y salida softmax de 6) entrenada en TensorFlow y cuantizada a
 *   Int8 con TensorFlow Lite, con una sola escala por capa (la librería TensorFlowLite_ESP32 solo usa una
 *   escala por capa, no una por neurona). El modelo (37744 bytes) está en `model_data.h` como un array de
 *   bytes en hexadecimal (`g_model`): son los bytes del archivo `.tflite` escritos en C, porque la placa no
 *   tiene sistema de archivos. Al ser `const` se queda en la flash, y `alignas(16)` lo coloca en una
 *   dirección múltiplo de 16, como necesita TensorFlow Lite. Cada ventana se clasifica en unos 3,5 ms
 *   (`tiempo_us`).
 *
 * @par 3. Envío solo cuando cambia la clase (con filtro de estabilidad)
 *   La placa clasifica unas 8 ventanas por segundo, pero solo publica un mensaje cuando la clase detectada
 *   cambia. Además, una clase nueva solo se da por buena si sale en 3 ventanas seguidas
 *   (`VENTANAS_ESTABLES`), así un fallo suelto de la red no genera mensajes ni correos; a cambio, un cambio
 *   real tarda unos 0,4 s en publicarse. En una prueba de 10 minutos en el modo GENERACION_RANDOM (un cambio
 *   de señal cada 10 s) se enviaron 60 mensajes, uno por cada cambio: unos 5,8 B/s frente a los 2000 B/s de
 *   enviar la señal entera.
 *
 * @par 4. Procesamiento Serverless con AWS Lambda, InfluxDB Cloud y Amazon SNS
 *   Los mensajes que llegan a AWS IoT Core disparan una Regla de IoT que invoca una función **AWS Lambda**:
 *   - **Registro en base de datos de series temporales:** guarda cada clasificación en **InfluxDB Cloud**
 *     (bucket `edge_esp32`).
 *   - **Alertas por correo (Amazon SNS, `AlertaSenal`):**
 *     - *Señal perdida:* la clase detectada es `Ruido`.
 *     - *Señal degradada:* la clase detectada es `OndaRuido`.
 *     - *Señal recuperada:* se vuelve a una onda limpia.
 *
 * @par 5. Modos de funcionamiento con una máquina de estados
 *   - **GENERACION_RANDOM** (al arrancar): la placa genera ella misma señales de prueba y cambia de tipo
 *     cada 10 s, para probar el sistema sin generador de señales.
 *   - **LABORATORIO**: lee la señal real del GPIO 4. Se activa con una pulsación del botón (GPIO 5) y se
 *     indica encendiendo el LED externo (GPIO 6). Con una doble pulsación se vuelve al modo de prueba.
 *
 * @section libs_sec Librerías utilizadas
 * - **WiFi.h / WiFiClientSecure.h:** conexión Wi-Fi y canal seguro TLS con los certificados de AWS.
 * - **PubSubClient.h:** cliente MQTT para publicar en AWS IoT Core.
 * - **TensorFlowLite_ESP32.h:** archivo principal de la librería. Está vacío, pero hace que PlatformIO detecte
 *   y compile la librería de TensorFlow Lite Micro. Las demás son partes de esa misma librería:
 *   - **schema_generated.h:** formato de los modelos `.tflite`, para leer el modelo con `GetModel()`.
 *   - **all_ops_resolver.h:** `AllOpsResolver`, la lista de operaciones (tipos de capa) que se saben calcular.
 *     Registra todas, aunque nuestra red solo usa FULLY_CONNECTED y SOFTMAX.
 *   - **micro_interpreter.h:** `MicroInterpreter`, el "motor" que ejecuta la red (`AllocateTensors()`, `Invoke()`).
 *   - **micro_error_reporter.h:** `MicroErrorReporter`, que escribe los errores de la librería.
 * - **model_data.h:** el modelo entrenado (`g_model`). Solo se usa para la inferencia: el entrenamiento se hizo
 *   antes en Python.
 *
 * @section ejemplo_sec Ejemplo de ejecución por el monitor serial
 * @code{.text}
 * [WiFi] Conectando a la red Wi-Fi: mi_red_wifi...
 * [WiFi] ¡Conectado! IP Placa: 192.168.x.x
 * [TFLite] Modelo cargado correctamente.
 * [MODO] GENERACIÓN ALEATORIA: señales de prueba creadas por la placa
 * [MQTT] Conectado a AWS IoT Core
 * [PRUEBA] Generando: Seno
 * Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/edge] -> {"clase": "Seno", "confianza": 0.99, "tiempo_us": 3457}
 * [PRUEBA] Generando: Cuadrada
 * Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/edge] -> {"clase": "Cuadrada", "confianza": 1.00, "tiempo_us": 3428}
 * [PRUEBA] Generando: Ruido
 * Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/edge] -> {"clase": "Ruido", "confianza": 1.00, "tiempo_us": 3504}
 * [MODO] LABORATORIO: señal real del GPIO 4
 * @endcode
 * Cada línea "Enviando" es un cambio de clase: mientras la señal no cambia, la placa sigue clasificando
 * ventanas pero no envía nada.
 */

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>

#include <TensorFlowLite_ESP32.h>                       // archivo principal: hace que PlatformIO compile la librería
#include "tensorflow/lite/micro/all_ops_resolver.h"     // para resolver las operaciones de cada capa de la red neuronal
#include "tensorflow/lite/micro/micro_error_reporter.h" // informa de errores de la red neuronal
#include "tensorflow/lite/micro/micro_interpreter.h"    // ejecuta la red neuronal
#include "tensorflow/lite/schema/schema_generated.h"    // lee el modelo de la red neuronal en formato FlatBuffer
#include "model_data.h"                                 // modelo entrenado como array de bytes (g_model)
#include "secrets.h"                                    // credenciales locales (no se sube a GitHub; ver secrets.example.h)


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
const char* CLIENT_ID = "ESP32_Edge";

/** @brief Tema MQTT para la publicación de los resultados de la clasificación. */
const char* TOPIC = "esp32/edge";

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


// --- 3. CONFIGURACIÓN EDGE COMPUTING ----------------------------------------------------------------

/** @brief Número de muestras por ventana (128 muestras a 1 kHz = 128 ms de señal). */
#define WINDOW_SIZE 128

/**
 * @brief Ventanas seguidas con la misma clase que hacen falta para publicarla (filtro de estabilidad).
 * @details La red acierta un 95 % de las ventanas, así que de vez en cuando falla una suelta. Un fallo casi
 *          nunca se repite 3 veces seguidas y la clase correcta sí, por lo que con 3 se eliminan casi todos
 *          los mensajes erróneos. Un cambio real tarda unos 0,4 s en publicarse (3 ventanas de 128 ms).
 */
const int VENTANAS_ESTABLES = 3;

/** @brief Nombres de las 6 clases, en el mismo orden que en el entrenamiento. */
const char* CLASES[6] = {"Seno", "Cuadrada", "Triangular", "Rampa", "Ruido", "OndaRuido"};


/** @brief Pin analógico de entrada de la señal (GPIO 4). */
const int ADC_PIN = 4;

/** @brief Pin del pulsador que cambia el modo de funcionamiento (va a GND y usa INPUT_PULLUP). */
const int BOTON_PIN = 5;

/** @brief Pin del LED externo que se enciende en el modo LABORATORIO. */
const int LED_MODO_PIN = 6;


/** @brief Tiempo que se mantiene cada tipo de señal en el modo de prueba (ms). */
const unsigned long T_CAMBIO_SENAL = 10000;

/** @brief Tiempo máximo entre las dos pulsaciones de una doble pulsación (ms). */
const unsigned long T_DOBLE_PULSACION = 500;

/** @brief Tiempo mínimo con el botón suelto para contar una nueva pulsación y no los rebotes (ms). */
const unsigned long T_REBOTE = 50;


// --- 4. VARIABLES GLOBALES ----------------------------------------------------------------------------

/**
 * @brief Resultado de la clasificación que se envía de TaskInference a TaskMQTT.
 * @details Cada mensaje de una cola solo puede llevar un elemento, así que los tres datos de un mismo
 *          diagnóstico se juntan en esta estructura (como un "sobre") para que viajen siempre juntos.
 */
struct InferenceResult {
    int clase;                  ///< Índice de la clase detectada (0-5), en el orden de CLASES
    float confianza;            ///< Probabilidad de esa clase (0-1)
    unsigned long tiempo_us;    ///< Tiempo que tarda la red en clasificar la ventana (microsegundos)
};


/** @brief Estados del pulsador (máquina de estados del botón, como la del ejemplo de clase). */
enum estadoBoton {SUELTO = 0, TRANS_PULSADO = 1, PULSADO = 2, TRANS_SUELTO = 3};

/** @brief Estado actual del pulsador. */
estadoBoton estadoBot = SUELTO;

/** @brief Lectura anterior del pulsador. */
bool anteriorBot = HIGH;

/** @brief Instante (ms) en el que se soltó el pulsador por última vez. */
unsigned long tSoltado = 0;

/** @brief Instante (ms) de la primera pulsación de una posible doble pulsación (0 si no hay ninguna). */
unsigned long tPrimeraPulsacion = 0;


/** @brief Modos de funcionamiento de la placa (máquina de estados general). */
enum modoFuncionamiento {GENERACION_RANDOM = 0, LABORATORIO = 1};

/** @brief Modo actual. La placa arranca en GENERACION_RANDOM. */
modoFuncionamiento modo = GENERACION_RANDOM;

/** @brief Clase que se está generando en el modo de prueba (-1 si todavía no hay ninguna). */
int claseGenerada = -1;

/** @brief Instante (ms) del último cambio de señal en el modo de prueba. */
unsigned long tCambioSenal = 0;


/** @brief Cola de ventanas de señal (TaskSampling -> TaskInference). Capacidad: 2 ventanas. */
QueueHandle_t signalQueue;

/** @brief Cola de resultados (TaskInference -> TaskMQTT). Capacidad: 5 resultados. */
QueueHandle_t mqttQueue;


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


/** @brief Tamaño de la memoria de trabajo de TensorFlow Lite (20 KB, valor con margen para una red pequeña). */
const int TENSOR_ARENA_SIZE = 20 * 1024;

/**
 * @brief Memoria de trabajo de TensorFlow Lite (tensor arena).
 * @details Aquí se guardan la entrada (128 valores), la salida (6 valores), los resultados intermedios de
 *          cada capa y las estructuras internas del intérprete. Los pesos de la red no van aquí: se leen
 *          directamente del modelo en la flash. `AllocateTensors()` reparte esta memoria y da error si se
 *          queda corta. `alignas(16)` la alinea como necesita TensorFlow Lite.
 */
alignas(16) uint8_t tensor_arena[TENSOR_ARENA_SIZE];

/**
 * @brief Puntero al intérprete de TensorFlow Lite que ejecuta la red neuronal.
 * @details El intérprete se crea en setup() y TaskInference lo usa para llamar a `Invoke()`. Es un puntero
 *          global para que la tarea pueda acceder a él sin copiarlo.
 */
tflite::MicroInterpreter* interprete;

/**
 * @brief Puntero al tensor de entrada de la red (128 casillas int8), dentro de `tensor_arena`.
 * @details Antes de cada `Invoke()` se escribe aquí la ventana. Sus `params.scale` y `params.zero_point`
 *          son los datos de la cuantización para pasar los valores reales a int8.
 */
TfLiteTensor* entrada;

/**
 * @brief Puntero al tensor de salida de la red (6 probabilidades int8, una por clase), dentro de `tensor_arena`.
 * @details Después de cada `Invoke()` se lee aquí el resultado. Con su `scale` y `zero_point` se pasa a una
 *          probabilidad entre 0 y 1: (valor - zero_point) * scale.
 */
TfLiteTensor* salida;


// --- 5. MODOS DE FUNCIONAMIENTO Y SEÑALES DE PRUEBA ------------------------------------------------

/**
 * @brief Número aleatorio decimal entre `minimo` y `maximo`.
 * @details El `random()` de Arduino solo devuelve enteros, así que se pide un entero entre 0 y 10000 y se
 *          pasa a un decimal dentro del rango (con 4 decimales de resolución).
 * @param minimo Valor mínimo.
 * @param maximo Valor máximo.
 * @return Número aleatorio entre los dos valores.
 */
float aleatorio(float minimo, float maximo) {
    return minimo + (maximo - minimo) * random(0, 10001) / 10000.0;
}

/**
 * @brief Ruido gaussiano de media 0 y desviación 1 (método de Box-Muller), como `np.random.normal`.
 * @details Arduino no tiene una función de ruido con distribución normal. La fórmula de Box-Muller la obtiene
 *          a partir de dos números aleatorios uniformes `u1` y `u2`. `u1` empieza en 0,0001 para no calcular
 *          log(0).
 * @return Valor de ruido.
 */
float ruidoGaussiano() {
    float u1 = aleatorio(0.0001, 1);
    float u2 = aleatorio(0, 1);
    return sqrt(-2 * log(u1)) * cos(2 * PI * u2);
}

/**
 * @brief Genera una ventana de 128 muestras de prueba igual que en el notebook de entrenamiento.
 *
 * @details Es la misma receta que el dataset del notebook, pasada a C++:
 *          0. Elige al azar la frecuencia (10-50 Hz), la fase (la ventana puede empezar en cualquier punto
 *             de la onda), el ruido de medida (0-3 %) y si la rampa sube o baja. En `OndaRuido` elige al
 *             azar una de las 4 ondas y un ruido grande (15-40 %).
 *          1. Dibuja la onda entre -1 y 1, punto a punto (t = i / 1000, a = 2·π·f·t + fase):
 *             seno = sin(a); cuadrada = +1 si sin(a) >= 0, si no -1; triangular = (2/π)·asin(sin(a));
 *             rampa = 2·fmod(f·t + fase/2π, 1) - 1 (con el signo cambiado si baja); ruido = ruidoGaussiano().
 *             Después le suma el ruido de medida (salvo a `Ruido`) y guarda el pico para normalizar.
 *          2. La pasa a valores del ADC (0-4095) con amplitud (300-1900) y offset (1848-2248, unos 1,65 V)
 *             al azar, como si viniera del pin, y corta lo que se salga del rango como haría el ADC.
 * @param clase Clase de la señal a generar (0-5).
 * @param muestras Array donde se guardan las 128 muestras.
 * @return Void.
 */
void generarVentana(int clase, int muestras[]) {
    float senal[WINDOW_SIZE];
    float f = aleatorio(10, 50);
    float fase = aleatorio(0, 2 * PI);
    int forma = clase;
    float ruido = aleatorio(0, 0.03);
    bool bajada = random(0, 2);         // La rampa puede subir o bajar (el generador puede dar las dos)

    if (clase == 5) {                   // si es OndaRuido se elige al azar una de las 4 ondas con mucho ruido
        forma = random(0, 4);
        ruido = aleatorio(0.15, 0.4);
    }

    // 1. Onda + ruido
    float pico = 0;
    for (int i = 0; i < WINDOW_SIZE; i++) {
        float t = i / 1000.0;
        float a = 2 * PI * f * t + fase;
        float valor;

        if (forma == 4) {               // Ruido puro
            valor = ruidoGaussiano();
        } else if (forma == 0) {        // Seno
            valor = sin(a);
        } else if (forma == 1) {        // Cuadrada
            valor = (sin(a) >= 0) ? 1.0 : -1.0;
        } else if (forma == 2) {        // Triangular
            valor = (2 / PI) * asin(sin(a));
        } else {                        // Rampa
            valor = 2 * fmod(f * t + fase / (2 * PI), 1.0) - 1;
            if (bajada) {
                valor = -valor;
            }
        }

        if (forma != 4) {
            valor += ruido * ruidoGaussiano(); // Ruido de medida (imita el de una lectura real)
        }
        senal[i] = valor;
        if (fabs(valor) > pico) {       // Se guarda el valor más alto para normalizar después a [-1, 1]
            pico = fabs(valor);
        }
    }

    // 2. Paso a valores del ADC (0-4095) con amplitud y offset al azar
    float amplitud = aleatorio(300, 1900);
    float offset = aleatorio(1848, 2248);
    for (int i = 0; i < WINDOW_SIZE; i++) {
        muestras[i] = constrain((int)round(offset + amplitud * senal[i] / pico), 0, 4095); // se corta si sale de rango ADC
    }
}

/**
 * @brief En el modo de prueba, cada 10 s elige al azar otro tipo de señal (distinto del actual).
 * @return Void.
 */
void elegirSenalPrueba() {
    if (claseGenerada >= 0 && millis() - tCambioSenal < T_CAMBIO_SENAL) {
        return;                         // Todavía no han pasado los 10 s: se sigue con la misma señal
    }
    int nueva = random(0, 6);
    while (nueva == claseGenerada) {    // Que no se repita la señal anterior
        nueva = random(0, 6);
    }
    claseGenerada = nueva;
    tCambioSenal = millis();
    Serial.println("[PRUEBA] Generando: " + String(CLASES[claseGenerada]));
}

/**
 * @brief Cambia el modo de funcionamiento, enciende o apaga el LED y lo avisa por el monitor serie.
 *
 * @details Todos los cambios de modo pasan por esta función, así el LED siempre coincide con el modo y no se
 *          repite código en los dos `case` de gestionarPulsacion(). Además reinicia dos variables:
 *          - `tPrimeraPulsacion`: para que una pulsación antigua no cuente como parte de una doble pulsación.
 *          - `claseGenerada` (al volver a GENERACION_RANDOM): para empezar enseguida con una señal nueva sin
 *            esperar los 10 s.
 * @param nuevoModo Modo al que se cambia (GENERACION_RANDOM o LABORATORIO).
 * @return Void.
 */
void cambiarModo(modoFuncionamiento nuevoModo) {
    modo = nuevoModo;
    tPrimeraPulsacion = 0;

    if (modo == LABORATORIO) {
        digitalWrite(LED_MODO_PIN, HIGH);
        Serial.println("[MODO] LABORATORIO: señal real del GPIO 4");
    } else {
        digitalWrite(LED_MODO_PIN, LOW);
        claseGenerada = -1;             // Para que empiece enseguida con una señal nueva
        Serial.println("[MODO] GENERACIÓN ALEATORIA: señales de prueba creadas por la placa");
    }
}

/**
 * @brief Máquina de estados general: decide qué hacer con cada pulsación según el modo actual.
 *
 * @details
 *          - En GENERACION_RANDOM: una pulsación pasa a LABORATORIO.
 *          - En LABORATORIO: una sola pulsación no cambia nada, solo se apunta la hora (`tPrimeraPulsacion`).
 *            Si llega una segunda en menos de 0,5 s (doble pulsación), se vuelve a GENERACION_RANDOM.
 *
 *          Los cambios se hacen siempre con cambiarModo().
 * @return Void.
 */
void gestionarPulsacion() {
    unsigned long ahora = millis();

    switch (modo) {
        case GENERACION_RANDOM:
            cambiarModo(LABORATORIO);
            break;
        case LABORATORIO:
            if (tPrimeraPulsacion != 0 && ahora - tPrimeraPulsacion < T_DOBLE_PULSACION) {
                cambiarModo(GENERACION_RANDOM);     // Segunda pulsación a tiempo: doble pulsación
            } else {
                tPrimeraPulsacion = ahora;          // Primera pulsación: se espera a ver si llega la segunda
            }
            break;
    }
}

/**
 * @brief Máquina de estados del pulsador (SUELTO, TRANS_PULSADO, PULSADO, TRANS_SUELTO).
 *
 * @details Se llama cada 1 ms desde TaskSampling. Al pasar de SUELTO a TRANS_PULSADO se cuenta una
 *          pulsación, pero solo si el botón llevaba más de 50 ms suelto, para no contar los rebotes.
 * @return Void.
 */
void actualizarBoton() {
    bool actual = digitalRead(BOTON_PIN);

    switch (estadoBot) {
        case SUELTO:
            if (anteriorBot == HIGH && actual == LOW) {
                estadoBot = TRANS_PULSADO;
                if (millis() - tSoltado > T_REBOTE) {
                    gestionarPulsacion();
                }
            }
            break;
        case TRANS_PULSADO:
            if (actual == LOW) {
                estadoBot = PULSADO;
            }
            break;
        case PULSADO:
            if (anteriorBot == LOW && actual == HIGH) {
                estadoBot = TRANS_SUELTO;
            }
            break;
        case TRANS_SUELTO:
            if (actual == HIGH) {
                estadoBot = SUELTO;
                tSoltado = millis();
            }
            break;
    }
    anteriorBot = actual;
}


// --- 6. TAREAS FREERTOS ----------------------------------------------------------------------------

/**
 * @brief Tarea de muestreo (Core 0, prioridad 2).
 *
 * @details
 *          1. Lee 128 muestras del ADC, una cada 1 ms (1 kHz), y revisa el pulsador en cada una.
 *          2. En GENERACION_RANDOM sustituye esas muestras por una ventana de prueba generada por la placa
 *             (y cada 10 s cambia de tipo de señal). Así los dos modos tardan lo mismo (128 ms por ventana).
 *          3. Normaliza la ventana igual que en el entrenamiento: resta la media (quita el offset), divide por
 *             el pico (quita la amplitud) y multiplica por 127. Queda entre -127 y 127, simétrico y dentro de
 *             un int8 (con 128 el pico positivo se desbordaría).
 *          4. Envía la ventana a `signalQueue`; si la cola está llena, la ventana se descarta y se avisa.
 * @param pvParameters No utilizado (FreeRTOS obliga a que toda tarea lo reciba; se pasa NULL).
 * @return Void.
 */
void TaskSampling(void* pvParameters) {
    int muestras[WINDOW_SIZE];  
    int8_t ventana[WINDOW_SIZE];

    while (true) {
        // 1. Lectura de 128 muestras a 1 kHz y revisión del pulsador
        for (int i = 0; i < WINDOW_SIZE; i++) {
            muestras[i] = analogRead(ADC_PIN);
            actualizarBoton();
            vTaskDelay(pdMS_TO_TICKS(1)); // libera 1ms, marca el ritmo de lectura a 1 kHz (delay (1) de freeRTOS)
        }

        // 2. En modo prueba las muestras leídas se sustituyen por una ventana generada por la placa
        if (modo == GENERACION_RANDOM) {
            elegirSenalPrueba();
            generarVentana(claseGenerada, muestras);
        }

        // 3. Normalización de la ventana (resta de la media y división por el pico)
        float media = 0;
        for (int i = 0; i < WINDOW_SIZE; i++) {
            media += muestras[i];
        }
        media = media / WINDOW_SIZE;

        float pico = 1;                 // Mínimo 1 para no dividir por 0 si la ventana es plana
        for (int i = 0; i < WINDOW_SIZE; i++) {
            if (fabs(muestras[i] - media) > pico) {
                pico = fabs(muestras[i] - media);
            }
        }

        for (int i = 0; i < WINDOW_SIZE; i++) {
            ventana[i] = round((muestras[i] - media) / pico * 127);
        }

        // 4. Envío de la ventana a la cola (sin esperar: si está llena, se descarta y se avisa)
        if (xQueueSend(signalQueue, ventana, 0) != pdPASS) {
            Serial.println("[AVISO] signalQueue llena: ventana descartada");
        }
    }
}

/**
 * @brief Tarea de inferencia (Core 1, prioridad 1).
 *
 * @details Espera sin límite (`portMAX_DELAY`) a que llegue una ventana; mientras espera no gasta CPU.
 *          1. Copia la ventana al tensor de entrada, pasándola al formato int8 de la red con su escala y su
 *             punto cero: entero = (ventana / 127) / scale + zero_point.
 *          2. Ejecuta la red neuronal (`Invoke()`) y mide con `micros()` cuánto tarda (`tiempo_us`). Solo
 *             mide el cálculo de la red, no la lectura de la ventana ni el envío.
 *          3. Busca la clase con mayor probabilidad y pasa su salida int8 a una confianza entre 0 y 1.
 *          4. Filtro de estabilidad: si la clase es la misma que en la ventana anterior (`claseCandidata`)
 *             suma una a `repeticiones`; si es otra, empieza a contar desde 1 con la nueva clase.
 *          5. Si la clase lleva `VENTANAS_ESTABLES` (3) ventanas seguidas y es distinta de la última enviada
 *             (`claseAnterior`), envía el resultado a `mqttQueue` con la confianza y el `tiempo_us` de esa
 *             tercera ventana. Si la cola está llena, avisa y no actualiza `claseAnterior`, para volver a
 *             intentarlo con la siguiente ventana y no perder el cambio.
 *
 *          Ejemplo: con las clases Seno, Seno, Seno, Triangular, Seno, Seno... solo se envía un "Seno" (en la
 *          tercera ventana); la "Triangular" suelta reinicia la cuenta, pero no llega a 3 y no se envía.
 * @param pvParameters No utilizado (FreeRTOS obliga a que toda tarea lo reciba; se pasa NULL).
 * @return Void.
 */
void TaskInference(void* pvParameters) {
    int8_t ventana[WINDOW_SIZE];
    int claseAnterior = -1;     // Última clase enviada (-1 = ninguna todavía, así la primera clase estable se envía)
    int claseCandidata = -1;    // Clase que se está comprobando (la de la ventana anterior)
    int repeticiones = 0;       // Ventanas seguidas que lleva la clase candidata

    while (true) {
        // Espera a que llegue una ventana nueva
        xQueueReceive(signalQueue, ventana, portMAX_DELAY); //portMAX_DELAY espera hasta que haya ventana

        // 1. Copia al tensor de entrada (con la cuantización int8 del modelo)
        for (int i = 0; i < WINDOW_SIZE; i++) {
            float x = ventana[i] / 127.0;                                               // queda entre [-1,1]
            int valor = round(x / entrada->params.scale) + entrada->params.zero_point;  // cuantización a int8 [-1 = -128, 1 = 127]
            entrada->data.int8[i] = constrain(valor, -128, 127);                        // se asegura el rango int8
        }

        // 2. Ejecución de la red neuronal (midiendo el tiempo de inferencia)
        unsigned long inicio = micros();
        interprete->Invoke();                           // se mide cuanto le cuesta a la red neuronal clasificar una ventana 
        unsigned long tiempo_us = micros() - inicio;

        // 3. Clase con mayor probabilidad y cálculo de la confianza
        int clase = 0;
        for (int i = 1; i < 6; i++) {
            if (salida->data.int8[i] > salida->data.int8[clase]) {
                clase = i;
            }
        }
        float confianza = (salida->data.int8[clase] - salida->params.zero_point) * salida->params.scale;

        // 4. Filtro de estabilidad: cuántas ventanas seguidas lleva la misma clase
        if (clase == claseCandidata) {
            repeticiones++;
        } else {
            claseCandidata = clase;
            repeticiones = 1;
        }

        // 5. Envío del resultado solo si la clase es estable (3 ventanas seguidas) y ha cambiado
        if (repeticiones >= VENTANAS_ESTABLES && clase != claseAnterior) {
            InferenceResult resultado = {clase, confianza, tiempo_us};
            if (xQueueSend(mqttQueue, &resultado, 0) == pdPASS) {
                claseAnterior = clase;          // Solo se apunta como enviada si ha entrado en la cola
            } else {
                Serial.println("[AVISO] mqttQueue llena: se reintentará con la siguiente ventana");
            }
        }
    }
}

/**
 * @brief Tarea de comunicaciones MQTT (Core 0, prioridad 1).
 *
 * @details Mismo funcionamiento que el `loop()` del proyecto IoT III:
 *          1. Mantenimiento y reconexión del socket MQTT. Si no puede conectar, espera 2 s y vuelve al
 *             principio del bucle con `continue` (el equivalente al `return` del `loop()`, porque una tarea
 *             no puede terminar).
 *          2. Temporización del apagado del LED RGB (después de 100 ms del envío).
 *          3. Publicación en JSON de cada resultado que llega a `mqttQueue`. Espera como mucho 10 ms para
 *             seguir llamando a `client.loop()` y que AWS no corte la conexión.
 * @param pvParameters No utilizado (FreeRTOS obliga a que toda tarea lo reciba; se pasa NULL).
 * @return Void.
 */
void TaskMQTT(void* pvParameters) {
    InferenceResult resultado;

    while (true) {
        // 1. Reconexión y mantenimiento del socket MQTT activo
        if (!client.connected()) {
            if (client.connect(CLIENT_ID)) {
                Serial.println("[MQTT] Conectado a AWS IoT Core");
            } else {
                Serial.println("[MQTT] Error al conectar (" + String(client.state()) + "), reintentando en 2 s...");
                delay(2000);
                continue;
            }
        }

        client.loop();

        // 2. Apagado temporizado del LED RGB (No bloqueante)
        if (ledActivo && (millis() - ledTiempoInicio >= LED_DURACION)) {
            neopixelWrite(RGB_BUILTIN, 0, 0, 0);
            ledActivo = false;
        }

        // 3. Publicación de los resultados que llegan de la cola (espera máxima de 10 ms)
        if (xQueueReceive(mqttQueue, &resultado, pdMS_TO_TICKS(10))) {

            // Formateo del payload JSON
            String payload = "{\"clase\": \"" + String(CLASES[resultado.clase]) +
                             "\", \"confianza\": " + String(resultado.confianza, 2) +
                             ", \"tiempo_us\": " + String(resultado.tiempo_us) + "}";

            Serial.println("Enviando MQTT PUBLISH a " + String(BROKER_IP) + " [" + String(TOPIC) + "] -> " + payload);

            // Envío del paquete a AWS IoT Core
            if (client.publish(TOPIC, payload.c_str())) {
                // Encendido del LED RGB en color Aqua (R: 0, G: 255, B: 255)
                neopixelWrite(RGB_BUILTIN, 0, 255, 255);
                ledActivo = true;
                ledTiempoInicio = millis();
            } else {
                Serial.println("[MQTT] Error al publicar paquete en AWS IoT Core.");
            }
        }
    }
}


// --- 7. SETUP ----------------------------------------------------------------------------

/**
 * @brief Configuración inicial de periféricos, red Wi-Fi, canal seguro mTLS, red neuronal y tareas.
 *
 * @details Inicializa la comunicación Serie, el LED RGB, el pulsador, el LED de modo y el ADC, conecta el
 *          ESP32-S3 a la red Wi-Fi en modo Estación (STA), instala las credenciales mTLS de AWS IoT Core, carga
 *          la red neuronal de TensorFlow Lite y crea las dos colas y las tres tareas FreeRTOS. La placa empieza
 *          en el modo GENERACION_RANDOM.
 * @return Void.
 */
void setup() {
    Serial.begin(115200);
    delay(4000);

    // Inicialización del LED RGB integrado
    pinMode(RGB_BUILTIN, OUTPUT);

    // Inicialización del pulsador (a GND, con la resistencia interna de pull-up) y del LED de modo
    pinMode(BOTON_PIN, INPUT_PULLUP);
    pinMode(LED_MODO_PIN, OUTPUT);
    digitalWrite(LED_MODO_PIN, LOW);

    // Inicialización del ADC (12 bits: valores de 0 a 4095)
    analogReadResolution(12);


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


    // Carga de la red neuronal de TensorFlow Lite (model_data.h) y creación del intérprete.
    // Son `static` para que sigan existiendo al terminar setup(), porque TaskInference los usa después.
    static tflite::MicroErrorReporter error_reporter;       // creacion objeto para reportar errores de TFLite
    static tflite::AllOpsResolver resolver;                 // creacion objeto para resolver operaciones de TFLite
    static tflite::MicroInterpreter interprete_estatico(    // creacion objeto interprete de TFLite
        tflite::GetModel(g_model), resolver, tensor_arena, TENSOR_ARENA_SIZE, &error_reporter); 
    interprete = &interprete_estatico;  // guarda dir objeto interprete en variable global para usarlo en TaskInference
    interprete->AllocateTensors();      // reparte los 20 KB de tensor_arena (entrada, salida y cálculos de cada capa)
    entrada = interprete->input(0);     // puntero al tensor de entrada (128 valores int8)
    salida = interprete->output(0);     // puntero al tensor de salida (6 probabilidades int8)
    Serial.println("[TFLite] Modelo cargado correctamente.");
    Serial.println("[MODO] GENERACIÓN ALEATORIA: señales de prueba creadas por la placa");


    // Creación de las colas
    signalQueue = xQueueCreate(2, WINDOW_SIZE * sizeof(int8_t));
    mqttQueue = xQueueCreate(5, sizeof(InferenceResult));


    // Creación de las tareas en su núcleo (Core 0: IO y red, Core 1: red neuronal)
    // (función, nombre, tamaño de la pila en bytes, parámetro, prioridad, handle, núcleo)
    // Pilas: TaskSampling usa unos 1200 B (listas de 128 valores), así que 4096 le sobran; TaskInference y
    // TaskMQTT llevan 8192, como el loop() de Arduino, por las llamadas internas de TensorFlow Lite y de TLS.
    xTaskCreatePinnedToCore(TaskSampling, "TaskSampling", 4096, NULL, 2, NULL, 0);
    xTaskCreatePinnedToCore(TaskInference, "TaskInference", 8192, NULL, 1, NULL, 1);
    xTaskCreatePinnedToCore(TaskMQTT, "TaskMQTT", 8192, NULL, 1, NULL, 0);
}


// --- 8. LOOP ----------------------------------------------------------------------------

/**
 * @brief Bucle principal. No se utiliza: todo el trabajo lo hacen las tres tareas FreeRTOS.
 * @return Void.
 */
void loop() {
    vTaskDelete(NULL);
}
