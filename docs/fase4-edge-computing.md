# Edge Computing con TinyML en ESP32-S3: Clasificación de Señales y Ruido

## Descripción General
En el proyecto IoT III la placa enviaba los datos a la nube y era AWS Lambda quien los procesaba. En este
proyecto el procesamiento se hace en el borde (Edge Computing): el ESP32-S3 recibe 1000 muestras por segundo,
las clasifica él mismo con una red neuronal y solo envía a la nube el resultado.

El trabajo se reparte entre los dos núcleos mediante tres tareas de FreeRTOS comunicadas por dos colas:

1. **CORE 0 - TaskSampling (prioridad 2):** lee el ADC (GPIO 4) a 1 kHz y forma ventanas de 128 muestras.
2. **CORE 1 - TaskInference (prioridad 1):** ejecuta la red neuronal sobre cada ventana.
3. **CORE 0 - TaskMQTT (prioridad 1):** publica los resultados en AWS IoT Core.

## Mejoras e Implementaciones Destacadas

**1. Arquitectura multinúcleo con FreeRTOS**

El `loop()` del proyecto IoT III se sustituye por tres tareas ancladas a núcleo (`xTaskCreatePinnedToCore`)
que se pasan los datos mediante colas (`signalQueue`, 2 ventanas, y `mqttQueue`, 5 resultados). Así el
muestreo no se detiene mientras se ejecuta la red neuronal o se envían mensajes. Los envíos a las colas no
esperan: si una cola está llena se avisa por el monitor serie, y en `mqttQueue` el cambio de clase se
reintenta con la siguiente ventana para no perderlo.

**2. Inferencia TinyML en el borde**

Red neuronal MLP (3 capas de 100 neuronas y salida softmax de 6) entrenada en TensorFlow y cuantizada a
Int8 con TensorFlow Lite, con una sola escala por capa (la librería TensorFlowLite_ESP32 solo usa una
escala por capa, no una por neurona). El modelo (37744 bytes) está en `model_data.h` como un array de
bytes en hexadecimal (`g_model`): son los bytes del archivo `.tflite` escritos en C, porque la placa no
tiene sistema de archivos. Al ser `const` se queda en la flash, y `alignas(16)` lo coloca en una
dirección múltiplo de 16, como necesita TensorFlow Lite. Cada ventana se clasifica en unos 3,5 ms
(`tiempo_us`).

**3. Envío solo cuando cambia la clase (con filtro de estabilidad)**

La placa clasifica unas 8 ventanas por segundo, pero solo publica un mensaje cuando la clase detectada
cambia. Además, una clase nueva solo se da por buena si sale en 3 ventanas seguidas
(`VENTANAS_ESTABLES`), así un fallo suelto de la red no genera mensajes ni correos; a cambio, un cambio
real tarda unos 0,4 s en publicarse. En una prueba de 10 minutos en el modo GENERACION_RANDOM (un cambio
de señal cada 10 s) se enviaron 60 mensajes, uno por cada cambio: unos 5,8 B/s frente a los 2000 B/s de
enviar la señal entera.

**4. Procesamiento Serverless con AWS Lambda, InfluxDB Cloud y Amazon SNS**

Los mensajes que llegan a AWS IoT Core disparan una Regla de IoT que invoca una función **AWS Lambda**:
- **Registro en base de datos de series temporales:** guarda cada clasificación en **InfluxDB Cloud**
(bucket `edge_esp32`).
- **Alertas por correo (Amazon SNS, `AlertaSenal`):**
- *Señal perdida:* la clase detectada es `Ruido`.
- *Señal degradada:* la clase detectada es `OndaRuido`.
- *Señal recuperada:* se vuelve a una onda limpia.

**5. Modos de funcionamiento con una máquina de estados**

- **GENERACION_RANDOM** (al arrancar): la placa genera ella misma señales de prueba y cambia de tipo
cada 10 s, para probar el sistema sin generador de señales.
- **LABORATORIO**: lee la señal real del GPIO 4. Se activa con una pulsación del botón (GPIO 5) y se
indica encendiendo el LED externo (GPIO 6). Con una doble pulsación se vuelve al modo de prueba.

## Librerías utilizadas
- **WiFi.h / WiFiClientSecure.h:** conexión Wi-Fi y canal seguro TLS con los certificados de AWS.
- **PubSubClient.h:** cliente MQTT para publicar en AWS IoT Core.
- **TensorFlowLite_ESP32.h:** archivo principal de la librería. Está vacío, pero hace que PlatformIO detecte
y compile la librería de TensorFlow Lite Micro. Las demás son partes de esa misma librería:
- **schema_generated.h:** formato de los modelos `.tflite`, para leer el modelo con `GetModel()`.
- **all_ops_resolver.h:** `AllOpsResolver`, la lista de operaciones (tipos de capa) que se saben calcular.
Registra todas, aunque nuestra red solo usa FULLY_CONNECTED y SOFTMAX.
- **micro_interpreter.h:** `MicroInterpreter`, el "motor" que ejecuta la red (`AllocateTensors()`, `Invoke()`).
- **micro_error_reporter.h:** `MicroErrorReporter`, que escribe los errores de la librería.
- **model_data.h:** el modelo entrenado (`g_model`). Solo se usa para la inferencia: el entrenamiento se hizo
antes en Python.

## Ejemplo de ejecución por el monitor serial
```text
[WiFi] Conectando a la red Wi-Fi: mi_red_wifi...
[WiFi] ¡Conectado! IP Placa: 192.168.x.x
[TFLite] Modelo cargado correctamente.
[MODO] GENERACIÓN ALEATORIA: señales de prueba creadas por la placa
[MQTT] Conectado a AWS IoT Core
[PRUEBA] Generando: Seno
Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/edge] -> {"clase": "Seno", "confianza": 0.99, "tiempo_us": 3457}
[PRUEBA] Generando: Cuadrada
Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/edge] -> {"clase": "Cuadrada", "confianza": 1.00, "tiempo_us": 3428}
[PRUEBA] Generando: Ruido
Enviando MQTT PUBLISH a xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com [esp32/edge] -> {"clase": "Ruido", "confianza": 1.00, "tiempo_us": 3504}
[MODO] LABORATORIO: señal real del GPIO 4
```
Cada línea "Enviando" es un cambio de clase: mientras la señal no cambia, la placa sigue clasificando
ventanas pero no envía nada.

## Archivos

**`main.cpp`**: Clasificación de señales con TinyML (Edge Computing) en el ESP32-S3 Dual-Core. El ESP32-S3 lee una señal analógica por el GPIO 4 a 1 kHz, la agrupa en ventanas de 128 muestras y la clasifica en la propia placa con una red neuronal MLP de TensorFlow Lite (Seno, Cuadrada, Triangular, Rampa, Ruido u Onda con ruido). Solo el resultado se publica en formato JSON en el tema `esp32/edge` de AWS IoT Core, donde una Regla de IoT invoca una función AWS Lambda que lo guarda en InfluxDB Cloud y envía alertas por correo con Amazon SNS. Un pulsador permite cambiar entre un modo de prueba con señales generadas por la propia placa y el modo laboratorio con la señal real.

## Referencia de funciones

### `float aleatorio(float minimo, float maximo)`

Número aleatorio decimal entre `minimo` y `maximo`.
El `random()` de Arduino solo devuelve enteros, así que se pide un entero entre 0 y 10000 y se
pasa a un decimal dentro del rango (con 4 decimales de resolución).
- `minimo`: Valor mínimo.
- `maximo`: Valor máximo.

*Devuelve:* Número aleatorio entre los dos valores.

### `float ruidoGaussiano()`

Ruido gaussiano de media 0 y desviación 1 (método de Box-Muller), como `np.random.normal`.
Arduino no tiene una función de ruido con distribución normal. La fórmula de Box-Muller la obtiene
a partir de dos números aleatorios uniformes `u1` y `u2`. `u1` empieza en 0,0001 para no calcular
log(0).

*Devuelve:* Valor de ruido.

### `void generarVentana(int clase, int muestras[])`

Genera una ventana de 128 muestras de prueba igual que en el notebook de entrenamiento.

Es la misma receta que el dataset del notebook, pasada a C++:
0. Elige al azar la frecuencia (10-50 Hz), la fase (la ventana puede empezar en cualquier punto
de la onda), el ruido de medida (0-3 %) y si la rampa sube o baja. En `OndaRuido` elige al
azar una de las 4 ondas y un ruido grande (15-40 %).
1. Dibuja la onda entre -1 y 1, punto a punto (t = i / 1000, a = 2·π·f·t + fase):
seno = sin(a); cuadrada = +1 si sin(a) >= 0, si no -1; triangular = (2/π)·asin(sin(a));
rampa = 2·fmod(f·t + fase/2π, 1) - 1 (con el signo cambiado si baja); ruido = ruidoGaussiano().
Después le suma el ruido de medida (salvo a `Ruido`) y guarda el pico para normalizar.
2. La pasa a valores del ADC (0-4095) con amplitud (300-1900) y offset (1848-2248, unos 1,65 V)
al azar, como si viniera del pin, y corta lo que se salga del rango como haría el ADC.
- `clase`: Clase de la señal a generar (0-5).
- `muestras`: Array donde se guardan las 128 muestras.

*Devuelve:* Void.

### `void elegirSenalPrueba()`

En el modo de prueba, cada 10 s elige al azar otro tipo de señal (distinto del actual).

*Devuelve:* Void.

### `void cambiarModo(modoFuncionamiento nuevoModo)`

Cambia el modo de funcionamiento, enciende o apaga el LED y lo avisa por el monitor serie.

Todos los cambios de modo pasan por esta función, así el LED siempre coincide con el modo y no se
repite código en los dos `case` de gestionarPulsacion(). Además reinicia dos variables:
- `tPrimeraPulsacion`: para que una pulsación antigua no cuente como parte de una doble pulsación.
- `claseGenerada` (al volver a GENERACION_RANDOM): para empezar enseguida con una señal nueva sin
esperar los 10 s.
- `nuevoModo`: Modo al que se cambia (GENERACION_RANDOM o LABORATORIO).

*Devuelve:* Void.

### `void gestionarPulsacion()`

Máquina de estados general: decide qué hacer con cada pulsación según el modo actual.

- En GENERACION_RANDOM: una pulsación pasa a LABORATORIO.
- En LABORATORIO: una sola pulsación no cambia nada, solo se apunta la hora (`tPrimeraPulsacion`).
Si llega una segunda en menos de 0,5 s (doble pulsación), se vuelve a GENERACION_RANDOM.

Los cambios se hacen siempre con cambiarModo().

*Devuelve:* Void.

### `void actualizarBoton()`

Máquina de estados del pulsador (SUELTO, TRANS_PULSADO, PULSADO, TRANS_SUELTO).

Se llama cada 1 ms desde TaskSampling. Al pasar de SUELTO a TRANS_PULSADO se cuenta una
pulsación, pero solo si el botón llevaba más de 50 ms suelto, para no contar los rebotes.

*Devuelve:* Void.

### `void TaskSampling(void* pvParameters)`

Tarea de muestreo (Core 0, prioridad 2).

1. Lee 128 muestras del ADC, una cada 1 ms (1 kHz), y revisa el pulsador en cada una.
2. En GENERACION_RANDOM sustituye esas muestras por una ventana de prueba generada por la placa
(y cada 10 s cambia de tipo de señal). Así los dos modos tardan lo mismo (128 ms por ventana).
3. Normaliza la ventana igual que en el entrenamiento: resta la media (quita el offset), divide por
el pico (quita la amplitud) y multiplica por 127. Queda entre -127 y 127, simétrico y dentro de
un int8 (con 128 el pico positivo se desbordaría).
4. Envía la ventana a `signalQueue`; si la cola está llena, la ventana se descarta y se avisa.
- `pvParameters`: No utilizado (FreeRTOS obliga a que toda tarea lo reciba; se pasa NULL).

*Devuelve:* Void.

### `void TaskInference(void* pvParameters)`

Tarea de inferencia (Core 1, prioridad 1).

Espera sin límite (`portMAX_DELAY`) a que llegue una ventana; mientras espera no gasta CPU.
1. Copia la ventana al tensor de entrada, pasándola al formato int8 de la red con su escala y su
punto cero: entero = (ventana / 127) / scale + zero_point.
2. Ejecuta la red neuronal (`Invoke()`) y mide con `micros()` cuánto tarda (`tiempo_us`). Solo
mide el cálculo de la red, no la lectura de la ventana ni el envío.
3. Busca la clase con mayor probabilidad y pasa su salida int8 a una confianza entre 0 y 1.
4. Filtro de estabilidad: si la clase es la misma que en la ventana anterior (`claseCandidata`)
suma una a `repeticiones`; si es otra, empieza a contar desde 1 con la nueva clase.
5. Si la clase lleva `VENTANAS_ESTABLES` (3) ventanas seguidas y es distinta de la última enviada
(`claseAnterior`), envía el resultado a `mqttQueue` con la confianza y el `tiempo_us` de esa
tercera ventana. Si la cola está llena, avisa y no actualiza `claseAnterior`, para volver a
intentarlo con la siguiente ventana y no perder el cambio.

Ejemplo: con las clases Seno, Seno, Seno, Triangular, Seno, Seno... solo se envía un "Seno" (en la
tercera ventana); la "Triangular" suelta reinicia la cuenta, pero no llega a 3 y no se envía.
- `pvParameters`: No utilizado (FreeRTOS obliga a que toda tarea lo reciba; se pasa NULL).

*Devuelve:* Void.

### `void TaskMQTT(void* pvParameters)`

Tarea de comunicaciones MQTT (Core 0, prioridad 1).

Mismo funcionamiento que el `loop()` del proyecto IoT III:
1. Mantenimiento y reconexión del socket MQTT. Si no puede conectar, espera 2 s y vuelve al
principio del bucle con `continue` (el equivalente al `return` del `loop()`, porque una tarea
no puede terminar).
2. Temporización del apagado del LED RGB (después de 100 ms del envío).
3. Publicación en JSON de cada resultado que llega a `mqttQueue`. Espera como mucho 10 ms para
seguir llamando a `client.loop()` y que AWS no corte la conexión.
- `pvParameters`: No utilizado (FreeRTOS obliga a que toda tarea lo reciba; se pasa NULL).

*Devuelve:* Void.

### `void setup()`

Configuración inicial de periféricos, red Wi-Fi, canal seguro mTLS, red neuronal y tareas.

Inicializa la comunicación Serie, el LED RGB, el pulsador, el LED de modo y el ADC, conecta el
ESP32-S3 a la red Wi-Fi en modo Estación (STA), instala las credenciales mTLS de AWS IoT Core, carga
la red neuronal de TensorFlow Lite y crea las dos colas y las tres tareas FreeRTOS. La placa empieza
en el modo GENERACION_RANDOM.

*Devuelve:* Void.

### `void loop()`

Bucle principal. No se utiliza: todo el trabajo lo hacen las tres tareas FreeRTOS.

*Devuelve:* Void.

## Variables y constantes

### `const char* ssid`

Nombre de la red Wi-Fi (SSID) del punto de acceso.

### `const char* password`

Contraseña de la red Wi-Fi.

### `const char* BROKER_IP`

Endpoint asignado en la consola de AWS IoT Core.

### `const int   BROKER_PORT`

Puerto seguro oficial mTLS de AWS IoT Core (8883).

### `const char* CLIENT_ID`

Identificador del cliente MQTT.

### `const char* TOPIC`

Tema MQTT para la publicación de los resultados de la clasificación.

### `const char* const CA_CERT`

Certificado CA Raíz de Amazon (AmazonRootCA1.pem) en formato PEM string literal.
Permite al ESP32 autenticar el servidor de AWS IoT Core.

### `const char* const CLIENT_CERT`

Certificado de cliente (xxx-certificate.pem.crt) emitido por AWS IoT Core.

### `const char* const CLIENT_KEY`

Clave privada RSA del cliente (xxx-private.pem.key).

### `#define WINDOW_SIZE 128`

Número de muestras por ventana (128 muestras a 1 kHz = 128 ms de señal).

### `const int VENTANAS_ESTABLES`

Ventanas seguidas con la misma clase que hacen falta para publicarla (filtro de estabilidad).
La red acierta un 95 % de las ventanas, así que de vez en cuando falla una suelta. Un fallo casi
nunca se repite 3 veces seguidas y la clase correcta sí, por lo que con 3 se eliminan casi todos
los mensajes erróneos. Un cambio real tarda unos 0,4 s en publicarse (3 ventanas de 128 ms).

### `const char* CLASES[6]`

Nombres de las 6 clases, en el mismo orden que en el entrenamiento.

### `const int ADC_PIN`

Pin analógico de entrada de la señal (GPIO 4).

### `const int BOTON_PIN`

Pin del pulsador que cambia el modo de funcionamiento (va a GND y usa INPUT_PULLUP).

### `const int LED_MODO_PIN`

Pin del LED externo que se enciende en el modo LABORATORIO.

### `const unsigned long T_CAMBIO_SENAL`

Tiempo que se mantiene cada tipo de señal en el modo de prueba (ms).

### `const unsigned long T_DOBLE_PULSACION`

Tiempo máximo entre las dos pulsaciones de una doble pulsación (ms).

### `const unsigned long T_REBOTE`

Tiempo mínimo con el botón suelto para contar una nueva pulsación y no los rebotes (ms).

### `struct InferenceResult`

Resultado de la clasificación que se envía de TaskInference a TaskMQTT.
Cada mensaje de una cola solo puede llevar un elemento, así que los tres datos de un mismo
diagnóstico se juntan en esta estructura (como un "sobre") para que viajen siempre juntos.

### `enum estadoBoton {SUELTO`

Estados del pulsador (máquina de estados del botón, como la del ejemplo de clase).

### `estadoBoton estadoBot`

Estado actual del pulsador.

### `bool anteriorBot`

Lectura anterior del pulsador.

### `unsigned long tSoltado`

Instante (ms) en el que se soltó el pulsador por última vez.

### `unsigned long tPrimeraPulsacion`

Instante (ms) de la primera pulsación de una posible doble pulsación (0 si no hay ninguna).

### `enum modoFuncionamiento {GENERACION_RANDOM`

Modos de funcionamiento de la placa (máquina de estados general).

### `modoFuncionamiento modo`

Modo actual. La placa arranca en GENERACION_RANDOM.

### `int claseGenerada`

Clase que se está generando en el modo de prueba (-1 si todavía no hay ninguna).

### `unsigned long tCambioSenal`

Instante (ms) del último cambio de señal en el modo de prueba.

### `QueueHandle_t signalQueue`

Cola de ventanas de señal (TaskSampling -> TaskInference). Capacidad: 2 ventanas.

### `QueueHandle_t mqttQueue`

Cola de resultados (TaskInference -> TaskMQTT). Capacidad: 5 resultados.

### `bool ledActivo`

Estado de activación del LED RGB.

### `unsigned long ledTiempoInicio`

Marca de tiempo (ms) en la que se encendió el LED RGB.

### `const unsigned long LED_DURACION`

Duración del encendido del LED RGB al publicar un paquete (ms).

### `WiFiClientSecure net`

Crea el túnel de seguridad TLS para la comunicación con el broker MQTT

### `PubSubClient client(net)`

Crea el cliente MQTT que se conectará al broker a través del túnel seguro TLS

### `const int TENSOR_ARENA_SIZE`

Tamaño de la memoria de trabajo de TensorFlow Lite (20 KB, valor con margen para una red pequeña).

### `alignas(16) uint8_t tensor_arena[TENSOR_ARENA_SIZE]`

Memoria de trabajo de TensorFlow Lite (tensor arena).
Aquí se guardan la entrada (128 valores), la salida (6 valores), los resultados intermedios de
cada capa y las estructuras internas del intérprete. Los pesos de la red no van aquí: se leen
directamente del modelo en la flash. `AllocateTensors()` reparte esta memoria y da error si se
queda corta. `alignas(16)` la alinea como necesita TensorFlow Lite.

### `tflite::MicroInterpreter* interprete`

Puntero al intérprete de TensorFlow Lite que ejecuta la red neuronal.
El intérprete se crea en setup() y TaskInference lo usa para llamar a `Invoke()`. Es un puntero
global para que la tarea pueda acceder a él sin copiarlo.

### `TfLiteTensor* entrada`

Puntero al tensor de entrada de la red (128 casillas int8), dentro de `tensor_arena`.
Antes de cada `Invoke()` se escribe aquí la ventana. Sus `params.scale` y `params.zero_point`
son los datos de la cuantización para pasar los valores reales a int8.

### `TfLiteTensor* salida`

Puntero al tensor de salida de la red (6 probabilidades int8, una por clase), dentro de `tensor_arena`.
Después de cada `Invoke()` se lee aquí el resultado. Con su `scale` y `zero_point` se pasa a una
probabilidad entre 0 y 1: (valor - zero_point) * scale.

---
*Documentación generada a partir de los comentarios Doxygen del código fuente.*
