# Fase 1 · Monitorización de calidad del aire por HTTPS (API WAQI)

El ESP32-S3 se conecta por Wi-Fi y consulta cada cierto tiempo la API REST de [WAQI](https://aqicn.org/api/) para una estación de Zaragoza.

## Lo interesante

La API devuelve un JSON grande con muchos campos. El reto era **quedarse solo con lo útil** accediendo por claves: ciudad, índice AQI, NO2, PM10 y la hora de la medición. Para ello se usa ArduinoJson v7 con valores por defecto (`|`), de modo que si falta una clave el programa no falla.

## Arquitectura

- **Aplicación:** HTTPS, método GET, respuesta JSON
- **Transporte:** TLS sobre TCP (puerto 443)
- **Red:** IPv4 por Wi-Fi en modo estación

## Salida por consola

```
[WiFi] ¡Conectado!
[HTTP] Consultando API de WAQI...
----------------- RESUMEN DE DATOS ----------------
"CIUDAD": Avda de Soria, Zaragoza, Spain
"AQI (air quality index)": 20
"NO2 (dióxido de nitrógeno)": 14.2 ug/m3
"PM10 (partículas gruesas)": 20.0 ug/m3
"TIMESTAMP": 2026-10-29 07:00:00
```

## Mejoras implementadas

- Temporización no bloqueante con `millis()` en lugar de `delay()`.
- LED RGB: azul si la respuesta llega bien, naranja si falla la petición HTTP y rojo si falla el parseo del JSON.
- `client.setInsecure()` para reducir memoria y acelerar la conexión. *Nota: en producción habría que validar el certificado de la CA.*
