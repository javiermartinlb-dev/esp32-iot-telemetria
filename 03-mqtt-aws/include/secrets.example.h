// Plantilla de credenciales: copia este archivo como "secrets.h" en esta misma carpeta
// y rellena tus valores. secrets.h está en .gitignore y no se sube a GitHub.
#pragma once

#define WIFI_SSID     "tu_red_wifi"
#define WIFI_PASSWORD "tu_contraseña"

// --- AWS IoT Core (mTLS) ---
// Endpoint de tu cuenta: consola de AWS IoT Core > Configuración
#define AWS_IOT_ENDPOINT "xxxxxxxxxxxxxx-ats.iot.us-east-1.amazonaws.com"
// Certificado raíz de Amazon (AmazonRootCA1.pem)
static const char AWS_ROOT_CA[] = R"(
-----BEGIN CERTIFICATE-----
...
-----END CERTIFICATE-----
)";
// Certificado del dispositivo (xxxx-certificate.pem.crt)
static const char AWS_CLIENT_CERT[] = R"(
-----BEGIN CERTIFICATE-----
...
-----END CERTIFICATE-----
)";
// Clave privada del dispositivo (xxxx-private.pem.key)
static const char AWS_CLIENT_KEY[] = R"(
-----BEGIN RSA PRIVATE KEY-----
...
-----END RSA PRIVATE KEY-----
)";

// --- Mosquitto en EC2 (TLS) ---
#define MOSQUITTO_HOST "ip_o_dominio_de_tu_ec2"
// Certificado de la CA que firmó el certificado del broker (ca.crt)
static const char MOSQUITTO_CA_CERT[] = R"(
-----BEGIN CERTIFICATE-----
...
-----END CERTIFICATE-----
)";
