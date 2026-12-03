"""
AWS Lambda: procesamiento_en_lambda

Se invoca desde una regla de AWS IoT Core (SELECT * FROM 'esp32/thing') con cada
mensaje del ESP32-S3. Guarda la lectura en DynamoDB y envía una alerta por SNS si la
temperatura sale del rango 36,5 °C – 40,0 °C.

Configuración: el ARN del topic de SNS se lee de la variable de entorno ARN_TEMA_SNS
(Configuración > Variables de entorno en la consola de Lambda), para no dejar el
número de cuenta de AWS en el código.
"""
import json
import os
import time
from decimal import Decimal

import boto3

# Inicialización de servicios de AWS SDK
dynamodb = boto3.resource('dynamodb')
tabla = dynamodb.Table('TelemetriaESP32')
sns = boto3.client('sns')
ARN_TEMA_SNS = os.environ['ARN_TEMA_SNS']

LIMITE_INFERIOR = 36.5
LIMITE_SUPERIOR = 40.0


def lambda_handler(event, context):
    # 1. Extracción de la temperatura enviada por la ESP32
    temperatura = float(event.get('temperatura', 0.0))
    epoch_time = int(time.time())
    fecha_hora = time.strftime('%Y-%m-%d %H:%M:%S', time.localtime(epoch_time))

    # 2. Guardado del mensaje en DynamoDB
    try:
        tabla.put_item(
            Item={
                'id': f"lectura_{epoch_time}",
                'fecha_hora': fecha_hora,
                'temperatura': Decimal(str(temperatura)),
            }
        )
        print(f"[DynamoDB] Registro guardado con éxito: {temperatura} °C ({fecha_hora})")
    except Exception as e:
        print(f"[DynamoDB ERROR] Error al escribir en la tabla: {str(e)}")

    # 3. Evaluación de límites de temperatura y emisión de alertas por SNS
    if temperatura < LIMITE_INFERIOR:
        asunto = "[ALERTA BAJA TEMPERATURA] ESP32-S3"
        mensaje = (
            f"Temperatura por debajo del umbral:\n\n"
            f"• Temperatura registrada: {temperatura} °C\n"
            f"• Límite inferior permitido: {LIMITE_INFERIOR} °C\n"
            f"• Fecha y Hora: {fecha_hora}\n\n"
            f"Estado: Peligro de sobreenfriamiento."
        )
        sns.publish(TopicArn=ARN_TEMA_SNS, Subject=asunto, Message=mensaje)
        print(f"[SNS Notificación] Correo de BAJA temperatura enviado ({temperatura} °C)")

    elif temperatura > LIMITE_SUPERIOR:
        asunto = "[ALERTA ALTA TEMPERATURA] ESP32-S3"
        mensaje = (
            f"Temperatura por encima del umbral:\n\n"
            f"• Temperatura registrada: {temperatura} °C\n"
            f"• Límite superior permitido: {LIMITE_SUPERIOR} °C\n"
            f"• Fecha y Hora: {fecha_hora}\n\n"
            f"Estado: Peligro de sobrecalentamiento."
        )
        sns.publish(TopicArn=ARN_TEMA_SNS, Subject=asunto, Message=mensaje)
        print(f"[SNS Notificación] Correo de ALTA temperatura enviado ({temperatura} °C)")

    else:
        print(f"[Estado OK] {temperatura} °C está dentro de los límites "
              f"({LIMITE_INFERIOR} °C - {LIMITE_SUPERIOR} °C).")

    return {
        'statusCode': 200,
        'body': json.dumps('Telemetría procesada y evaluada correctamente'),
    }
