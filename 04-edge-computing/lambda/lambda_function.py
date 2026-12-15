import json
import os
import time
import urllib.parse
import urllib.request

import boto3

# Configuración de InfluxDB Cloud (el token se guarda en una variable de entorno de la Lambda)
INFLUX_URL = "https://us-east-1-1.aws.cloud2.influxdata.com"
INFLUX_BUCKET = "edge_esp32"
INFLUX_TOKEN = os.environ['INFLUX_TOKEN']

# Configuración de Amazon SNS
sns = boto3.client('sns')
ARN_TEMA_SNS = os.environ['ARN_TEMA_SNS']  # ARN del tema SNS (variable de entorno de la Lambda)

CLASES = ['Seno', 'Cuadrada', 'Triangular', 'Rampa', 'Ruido', 'OndaRuido']
CLASES_ALERTA = ['Ruido', 'OndaRuido']   # Señal perdida o degradada


def escribir_influx(linea):
    """Guarda una línea (formato line protocol) en el bucket de InfluxDB."""
    url = f"{INFLUX_URL}/api/v2/write?bucket={INFLUX_BUCKET}&precision=ms"
    peticion = urllib.request.Request(url, data=linea.encode('utf-8'), method='POST',
                                      headers={'Authorization': f"Token {INFLUX_TOKEN}"})
    urllib.request.urlopen(peticion, timeout=5)


def consultar_influx(consulta):
    """Hace una consulta InfluxQL y devuelve las filas como una lista de diccionarios."""
    parametros = urllib.parse.urlencode({'db': INFLUX_BUCKET, 'q': consulta})
    peticion = urllib.request.Request(f"{INFLUX_URL}/query?{parametros}",
                                      headers={'Authorization': f"Token {INFLUX_TOKEN}"})
    respuesta = json.loads(urllib.request.urlopen(peticion, timeout=5).read())
    filas = []
    for serie in respuesta['results'][0].get('series', []):
        for valores in serie['values']:
            filas.append(dict(zip(serie['columns'], valores)))
    return filas


def lambda_handler(event, context):

    # 1. Extracción del resultado enviado por la ESP32
    clase = event.get('clase', 'Desconocida')
    confianza = float(event.get('confianza', 0))
    tiempo_us = int(event.get('tiempo_us', 0))
    epoch_ms = int(time.time() * 1000)
    fecha_hora = time.strftime('%Y-%m-%d %H:%M:%S', time.gmtime(epoch_ms / 1000))

    # 2. Historial de los últimos 5 minutos (se consulta antes de guardar el resultado nuevo)
    try:
        historial = consultar_influx("SELECT clase, confianza, tiempo_us FROM clasificacion WHERE time > now() - 5m")
    except Exception as e:
        print(f"[InfluxDB ERROR] Error al consultar el historial: {str(e)}")
        historial = []

    # 3. Guardado del resultado en InfluxDB
    try:
        escribir_influx(f'clasificacion clase="{clase}",confianza={confianza},tiempo_us={tiempo_us}i {epoch_ms}')
        print(f"[InfluxDB] Registro guardado con éxito: {clase} ({confianza}) {tiempo_us} us")
    except Exception as e:
        print(f"[InfluxDB ERROR] Error al escribir en el bucket: {str(e)}")

    # 4. ¿Hay que avisar? Si la señal se pierde, se degrada o se recupera
    clase_anterior = historial[-1]['clase'] if historial else None

    if clase == 'Ruido':
        asunto = "[ALERTA SENAL PERDIDA] ESP32-S3"
        estado = "Solo se detecta ruido - posible desconexión de la señal."
    elif clase == 'OndaRuido':
        asunto = "[AVISO SENAL DEGRADADA] ESP32-S3"
        estado = "La señal tiene un nivel de ruido elevado."
    elif clase_anterior in CLASES_ALERTA:
        asunto = "[SENAL RECUPERADA] ESP32-S3"
        estado = "La señal vuelve a ser correcta."
    else:
        print(f"[Estado OK] Señal detectada: {clase}")
        return {
            'statusCode': 200,
            'body': json.dumps('Clasificación guardada correctamente')
        }

    # 5. Como máximo un correo cada 30 segundos (los correos enviados se guardan en InfluxDB)
    try:
        correos = consultar_influx("SELECT clase FROM alertas WHERE time > now() - 30s")
    except Exception as e:
        correos = []

    if correos:
        print("[SNS] Ya se envió un correo hace menos de 30 s, no se envía otro.")
        return {
            'statusCode': 200,
            'body': json.dumps('Clasificación guardada (correo no enviado)')
        }

    # 6. Resumen de los últimos 5 minutos
    filas = historial + [{'clase': clase, 'confianza': confianza, 'tiempo_us': tiempo_us}]

    veces = ""
    for nombre in CLASES:
        n = sum(1 for f in filas if f['clase'] == nombre)
        if n > 0:
            veces += f"   - {nombre}: {n}\n"

    confianza_media = sum(f['confianza'] for f in filas) / len(filas)
    tiempo_medio = sum(f['tiempo_us'] for f in filas) / len(filas)

    mensaje = (
        f"Cambio en la señal detectado por la ESP32-S3:\n\n"
        f"• Clase detectada: {clase}\n"
        f"• Confianza: {confianza:.2f}\n"
        f"• Fecha y Hora: {fecha_hora} (UTC)\n\n"
        f"Resumen de los últimos 5 minutos:\n"
        f"• Veces que ha aparecido cada estado:\n{veces}"
        f"• Cambios de estado: {len(filas) - 1}\n"
        f"• Confianza media: {confianza_media:.2f}\n"
        f"• Tiempo medio de inferencia: {tiempo_medio:.0f} us\n\n"
        f"Estado: {estado}"
    )

    sns.publish(
        TopicArn=ARN_TEMA_SNS,
        Subject=asunto,
        Message=mensaje
    )
    print(f"[SNS Notificación] Correo enviado: {asunto}")

    # 7. Registro del correo enviado en InfluxDB
    try:
        escribir_influx(f'alertas clase="{clase}" {epoch_ms}')
    except Exception as e:
        print(f"[InfluxDB ERROR] Error al guardar el correo enviado: {str(e)}")

    return {
        'statusCode': 200,
        'body': json.dumps('Clasificación guardada y correo enviado')
    }
