# Fase 4 · Edge Computing con TinyML: clasificación de señales en el ESP32-S3

En la fase 3 la placa mandaba los datos crudos a la nube y era AWS Lambda quien los procesaba. Aquí el procesamiento se hace **en el borde**. El ESP32-S3 lee una señal analógica a 1 kHz, la clasifica él mismo con una red neuronal y **solo envía a la nube el resultado**, y solo cuando cambia.

```mermaid
flowchart LR
    subgraph ESP["ESP32-S3 (FreeRTOS, 2 núcleos)"]
        direction LR
        S["Core 0 · TaskSampling<br/>ADC GPIO 4 a 1 kHz<br/>ventanas de 128 muestras"] -- signalQueue (2) --> I["Core 1 · TaskInference<br/>red neuronal TFLite Micro<br/>Int8 · ~3,5 ms"]
        I -- mqttQueue (5) --> M["Core 0 · TaskMQTT<br/>JSON solo si cambia la clase"]
    end
    M -- MQTT + mTLS --> IOT[AWS IoT Core]
    IOT --> L[AWS Lambda]
    L --> DB[(InfluxDB Cloud)]
    L --> SNS[Alertas SNS por email]
    PC["PC · TensorFlow / Keras<br/>entrenamiento + cuantización Int8"] -.->|"model_data.h"| I
```

## Cómo funciona

| Paso | Qué ocurre |
|---|---|
| **1. Muestreo** (Core 0, prioridad 2) | Lee el ADC (GPIO 4) a 1 kHz, forma ventanas de 128 muestras (128 ms), las normaliza a `int8` y las pasa por `signalQueue`. |
| **2. Inferencia** (Core 1, prioridad 1) | Ejecuta la red con TensorFlow Lite Micro y obtiene la clase y la confianza. Una clase nueva solo se acepta si sale en **3 ventanas seguidas** (filtro de estabilidad). |
| **3. Publicación** (Core 0, prioridad 1) | Publica `{"clase", "confianza", "tiempo_us"}` en `esp32/edge` de AWS IoT Core, solo cuando la clase cambia. |
| **4. Nube** | Una regla de IoT invoca a Lambda, que guarda el resultado en InfluxDB Cloud y manda un correo por SNS si la señal se pierde (`Ruido`), se degrada (`OndaRuido`) o se recupera. |

**Clases:** Seno, Cuadrada, Triangular, Rampa, Ruido y Onda con ruido.

**Modos** (máquina de estados con pulsador en GPIO 5 y LED en GPIO 6):
- `GENERACION_RANDOM`: la placa genera sus propias señales de prueba y cambia de tipo cada 10 s.
- `LABORATORIO`: lee la señal real de un generador de señales.

## El modelo

- **Datos:** 18.000 ventanas sintéticas (3.000 por clase) generadas en Python, con frecuencia, fase, amplitud, offset y ruido aleatorios.
- **Normalización por ventana:** se resta la media y se divide por el pico. La placa hace exactamente lo mismo, sin depender de los datos de entrenamiento.
- **Red:** MLP de 3 capas densas de 100 neuronas y salida softmax de 6, con EarlyStopping.
- **Cuantización:** TensorFlow Lite con Int8 y *representative dataset*. El modelo ocupa **37.744 bytes** y se exporta como array de C (`include/model_data.h`).

## Resultados

| Métrica | Valor |
|---|---|
| Acierto en test | **94,9 %** (98,5 % en entrenamiento) |
| Tiempo de inferencia en la placa | **~3,5 ms** por ventana |
| Uso de memoria | 22,2 % de RAM · 16,9 % de flash · 20 KB de *tensor arena* |
| Señal real del generador | 5 de 5 tipos reconocidos (Seno, Cuadrada, Triangular, Rampa, Ruido) |
| Datos enviados (prueba de 10 min) | **~5,8 B/s** frente a 2.000 B/s de enviar la señal entera |

La confusión principal está entre *Rampa* y *Onda con ruido*: el salto brusco de la rampa se parece al ruido.

## Estructura

```
04-edge-computing/
├── platformio.ini
├── include/
│   ├── model_data.h          # red neuronal cuantizada (array de bytes)
│   └── secrets.example.h     # plantilla de credenciales
├── src/main.cpp              # tareas FreeRTOS, inferencia y MQTT
├── lambda/lambda_function.py # InfluxDB Cloud + alertas SNS
└── training/
    ├── entrenamiento_modelo.ipynb
    ├── modelo_senales.h5
    └── modelo_senales.tflite
```

## Cómo ejecutarlo

1. Abre la carpeta `04-edge-computing` en **VS Code con PlatformIO**.
2. Copia `include/secrets.example.h` como `include/secrets.h` y rellena el Wi-Fi, el endpoint de AWS IoT Core y los certificados del dispositivo.
3. Si hace falta, ajusta `upload_port` en `platformio.ini`.
4. Compila y sube. El monitor serie va a 115200 baudios.
5. Para la Lambda, define estas variables de entorno: `INFLUX_TOKEN` (token de InfluxDB Cloud) y `ARN_TEMA_SNS` (ARN del tema SNS).

Para reentrenar la red, ejecuta el notebook de `training/`. Al final regenera `include/model_data.h`; solo hay que volver a compilar.

Documentación detallada de funciones y variables: [docs/fase4-edge-computing.md](../docs/fase4-edge-computing.md).
