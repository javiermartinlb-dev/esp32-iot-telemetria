# Proyecto IoT: Monitorización Ambiental REST/HTTPS (WAQI)

## Descripción General
Este sistema realiza la captura y monitorización en tiempo real de indicadores de calidad del aire desde
el microcontrolador ESP32-S3 mediante el consumo del servicio Web RESTful de **WAQI** vía **HTTPS GET**.

## Arquitectura del Sistema y Protocolos
- **Capa de Aplicación:** HTTPS (Método GET, respuestas codificadas en formato JSON).
- **Capa de Seguridad / Transporte:** TLS/SSL sobre TCP (Puerto `443`) con derivación SSL (`setInsecure()`).
- **Capa de Red:** IPv4 a través de interfaz Wi-Fi en modo Estación (STA).
- **Procesamiento de Datos:** Deserialización y búsqueda por claves mediante **ArduinoJson v7**.
- **Control de Flujo:** Temporización asíncrona no bloqueante mediante la función `millis()`.

## Ejemplos de Salida en Consola Serie

```text
--- INICIANDO PROGRAMA ---
[WiFi] Conectando al iPhone...
...
[WiFi] ¡Conectado!
[WiFi] IP asignada: 172.20.10.6

[HTTP] Consultando API de WAQI...

----------------- RESUMEN DE DATOS -----------------
"CIUDAD": Avda de Soria, Zaragoza, Spain
"AQI (air quality index)": 20
"NO2 (dióxido de nitrógeno) ": 14.2 ug/m3
"PM10 (partículas gruesas) ": 20.0 ug/m3
"TIMESTAMP": 2026-10-29 07:00:00
----------------------------------------------------
```

## Mejoras del Sistema

**1. Optimización HTTPS (Mode Insecure)**

La función `client`.setInsecure() desactiva la validación de certificados SSL de la CA, reduciendo el consumo de memoria RAM y acelerando la conexión.

**2. Deserialización Segura con Fallbacks**

Se utiliza `ArduinoJson` con operadores OR (`|`) para asegurar valores por defecto en caso de ausencia de nodos en el JSON devuelto.

**3. Temporización No Bloqueante**

Sustitución de `delay(`) por control de ciclos basado en `millis(`) para mantener la CPU libre entre peticiones.

**4. Monitorización por led RGB no bloqueante**

Se implementa un indicador luminoso (LED RGB) con la función nativa `rgbLedWrite(`) que parpadea al recibir la respuesta de la API,
proporcionando feedback visual inmediato al usuario: en azul en caso de recibir correctamente la respuesta, en naranja en caso de error
en la petición HTTP y en rojo en caso de error en el parseo del JSON.

## Archivos

**`main.cpp`**: Cliente IoT en ESP32-S3 para recabado de datos sobre la calidad del aire en tiempo real de la API de "WAQI". Este programa corre en la ESP32-S3: se conecta a la red Wi-Fi de mi iPhone (conexión hotspot) para realizar peticiones HTTPS periódicas (cada 6 segundos) a la API de World Air Quality Index (WAQI). Se procesa el JSON devuelto y se muestran los resultados formateados por la terminal.

## Referencia de funciones

### `void realizarPeticionAPI()`

Realiza una petición HTTPS GET a la API de WAQI y procesa la respuesta en formato JSON.
Verifica la conexión Wi-Fi activa, omite la validación del certificado SSL,
ejecuta la llamada HTTP GET y parsea la respuesta con fallbacks. Se imprime la respuesta y se activa un
parpadeo del LED RGB azul como feedback visual de que se ha realizado correctamente la petición.
Si ocurre algún error en la petición o en el parseo, se notifica por consola y LED (naranja error HTTP,
rojo error JSON) y se finaliza la ejecución.

*Devuelve:* Void.

### `void setup()`

Bucle inicial al arrancar la placa.
Inicializa el puerto serie a 115200 baudios, configura la interfaz Wi-Fi
en modo Estación (STA) y bloquea la ejecución hasta establecer la conexión con el iPhone.

*Devuelve:* Void.

### `void loop()`

Bucle principal de ejecución del programa.
Evalúa periódicamente el tiempo transcurrido mediante la función millis() sin bloquear
el procesamiento, invocando a `realizarPeticionAPI()` cada vez que se supera `timerDelay`.
También implementa el apagado del led RGB tras un tiempo de encendido definido por `LED_DURACION` (100ms).

*Devuelve:* Void.

## Variables y constantes

### `const char* ssid`

Nombre de la red Wi-Fi (SSID) del iPhone (conexión hotspot).

### `const char* password`

Contraseña de acceso a la red Wi-Fi.

### `const char* api_url`

URL con el token de la API de WAQI.
> **Nota:** Se utiliza el parámetro 'here' para aplicar geolocalización automática de la IP.

### `const unsigned long timerDelay`

Consultas periódicas a la API en milisegundos (cada 6sec).

### `unsigned long lastTime`

Utilizada para el control no bloqueante.

### `bool ledActivo`

Estado de activación del LED RGB.

### `unsigned long ledTiempoInicio`

Marca de tiempo (ms) en la que se encendió el LED RGB.

### `const unsigned long LED_DURACION`

Duración del encendido del LED RGB en milisegundos (0.1 segundos).

---
*Documentación generada a partir de los comentarios Doxygen del código fuente.*
