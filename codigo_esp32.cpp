#define BLYNK_TEMPLATE_ID "*********"
#define BLYNK_TEMPLATE_NAME "*********"
#define BLYNK_AUTH_TOKEN "*********"

// Bibliotecas
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <BlynkSimpleEsp32_SSL.h>
#include "sMQTTBroker.h"
#include "DFRobot_MICS.h"
#include <Wire.h>
#include "Adafruit_HTU21DF.h"

// Configuracoes de Rede
const char* ssid = "*********";
const char* password = "*********";

// Configuracao do Broker MQTT Interno
class MyBroker : public sMQTTBroker {
public:
    bool onEvent(sMQTTEvent *event) override {
        return true;
    }
};
MyBroker broker;
const unsigned short mqttPort = 1883;

// Configuracao do Sensor MiCS
#define CALIBRATION_TIME   2    // Tempo de calibracao de 2 minutos
#define ADC_PIN            34   // Pino analogico conectado a AO 
#define POWER_PIN          32   // Pino digital conectado a EN 

// Configuracao dos LEDs de Alerta Visual (NR-01 / NR-09 / NR-15)
#define LED_ALERTA_1       25   // Pino digital para o LED 1 (10 / 20 / 30 ppm)
#define LED_ALERTA_2       26   // Pino digital para o LED 2 (20 / 30 ppm)

// Configuracao dos Sensores (HTU21D: SDA = 21, SCL = 22)
DFRobot_MICS_ADC mics(ADC_PIN, POWER_PIN);
Adafruit_HTU21DF htu = Adafruit_HTU21DF();

int numeroMonitoramento = 1;

// Controle de Tempo para Monitoramento
unsigned long ultimaLeitura = 0;
const long intervaloLeitura = 5000; // 5 segundos

// Controle de Pisca dos LEDs para o Estagio 3 (nao bloqueante)
bool alertaCritico = false;
unsigned long ultimoPisca = 0;
const long intervaloPisca = 300; // Intervalo de 300 ms entre liga/desliga
bool estadoLeds = false;

// Tarefa do Broker (Nucleo 0)
void brokerTaskCode(void * parameter) {
  for(;;) {
    broker.update();
    delay(10);
  }
}

void setup() {
  Serial.begin(115200);
  while (!Serial);

  // Configura os pinos dos LEDs como saida e garante que iniciem apagados
  pinMode(LED_ALERTA_1, OUTPUT);
  pinMode(LED_ALERTA_2, OUTPUT);
  digitalWrite(LED_ALERTA_1, LOW);
  digitalWrite(LED_ALERTA_2, LOW);

  // Forca a resolucao do ADC para 10 bits (0-1023)
  analogReadResolution(10);

  WiFi.setSleep(false);
  WiFi.begin(ssid, password);
  Serial.print("Conectando ao Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
      delay(500);
      Serial.print(".");
  }

  Serial.println("\nConexão Wi-Fi estabelecida!");
  Serial.print("IP externo para o MQTT Explorer:\t");
  Serial.println(WiFi.localIP());

  // Inicia o Broker MQTT local no Nucleo 0
  broker.init(mqttPort);
  Serial.println("Broker MQTT interno iniciado!");

  xTaskCreatePinnedToCore(
    brokerTaskCode,
    "BrokerTask",
    10000,
    NULL,
    1,
    NULL,
    0
  );

  // 1. Inicializa o Sensor HTU21D
  Serial.println("\nConfigurando o Sensor HTU21D");
  Wire.begin(21, 22);

  if (!htu.begin()) {
    Serial.println("Erro: Sensor HTU21D não encontrado! Verifique as conexões SDA/SCL.");
  } else {
    Serial.println("Sensor HTU21D conectado com sucesso!");
  }

  // 2. Inicializa o Sensor MiCS
  Serial.println("\nConfigurando o Sensor MiCS");
  while (!mics.begin()) {
    Serial.println("Nenhum dispositivo MiCS encontrado! Verifique as conexoes.");
    delay(1000);
  }
  Serial.println("Dispositivo MiCS conectado com sucesso!");

  uint8_t mode = mics.getPowerState();
  if (mode == SLEEP_MODE) {
    mics.wakeUpMode();
    Serial.println("Sensor MiCS acordou com sucesso!");
  } else {
    Serial.println("Sensor MiCS ja esta no modo de funcionamento.");
  }

  Serial.println("Aquecendo a resistencia do sensor MiCS (Aprox. 2 minutos)...");
  while (!mics.warmUpTime(CALIBRATION_TIME)) {
    Serial.println("Por favor, aguarde o fim do tempo de aquecimento!");
    delay(1000);
  }
  Serial.println("O sensor MiCS esta pronto para uso.");

  // Inicializa a comunicacao segura com o servidor Blynk
  Blynk.config(BLYNK_AUTH_TOKEN);

  // Primeira leitura ocorre imediatamente
  ultimaLeitura = millis() - intervaloLeitura;
}

void loop() {
  // Mantem a comunicacao ativa com o servidor Blynk
  Blynk.run();

  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("Conexão Wi-Fi perdida. Reconectando...");
    WiFi.disconnect();
    WiFi.reconnect();
    delay(1000);
  }

  if (millis() - ultimaLeitura >= intervaloLeitura) {
    ultimaLeitura = millis();

    // Le os dados do HTU21D
    float temp = htu.readTemperature();
    float hum = htu.readHumidity();

    // Le os dados do MiCS
    float nh3Concentration = mics.getGasData(NH3);

    // Monta a mensagem principal para o MQTT Explorer e Data Converter
    String payload = "Monitoramento: " + String(numeroMonitoramento) + "\n";
    String statusHtu = "";
    String statusNh3 = "";
    bool falhaHtu = false;

    // Validacao e envio da Temperatura e Umidade
    if (isnan(temp) || isnan(hum)) {
      payload += "ALERTA: Falha na leitura do sensor HTU21D!\n";
      statusHtu = "Falha no sensor HTU21D";
      falhaHtu = true;
    } else {
      payload += "Temperatura: " + String(temp, 1) + " °C\n";
      payload += "Umidade: " + String(hum, 1) + " %\n";

      Blynk.virtualWrite(V2, temp);
      Blynk.virtualWrite(V3, hum);
    }

    // Validacao da Amonia, envio ao Blynk e alerta visual (NR-01/NR-09/NR-15)
    if (nh3Concentration < 0.0) {
      payload += "ALERTA: Falha na leitura interna do sensor MiCS!\n";
      statusNh3 = "Falha no sensor MiCS";
      alertaCritico = false;
      estadoLeds = false;
      digitalWrite(LED_ALERTA_1, LOW);
      digitalWrite(LED_ALERTA_2, LOW);
    } else {
      payload += "Amônia NH3: " + String(nh3Concentration, 2) + " ppm\n";
      Blynk.virtualWrite(V0, nh3Concentration);

      if (nh3Concentration >= 30.0) {
        statusNh3 = "Risco Grave e Iminente (>= 30 ppm)";
        alertaCritico = true;
      } else if (nh3Concentration >= 20.0) {
        statusNh3 = "Limite de Tolerância Atingido (>= 20 ppm)";
        alertaCritico = false;
        estadoLeds = false;
        digitalWrite(LED_ALERTA_1, HIGH);
        digitalWrite(LED_ALERTA_2, HIGH);
      } else if (nh3Concentration >= 10.0) {
        statusNh3 = "Nível de Ação Preventivo (>= 10 ppm)";
        alertaCritico = false;
        estadoLeds = false;
        digitalWrite(LED_ALERTA_1, HIGH);
        digitalWrite(LED_ALERTA_2, LOW);
      } else {
        statusNh3 = "Operação Normal";
        alertaCritico = false;
        estadoLeds = false;
        digitalWrite(LED_ALERTA_1, LOW);
        digitalWrite(LED_ALERTA_2, LOW);
      }
    }

    // Combina o status para preservar eventual falha do HTU21D sem sobrescrita
    String statusFinal = falhaHtu ? (statusHtu + " | " + statusNh3) : statusNh3;
    payload += "Status: " + statusFinal + "\n\n";
    Blynk.virtualWrite(V1, statusFinal);

    Serial.println("\nNova Leitura dos sensores");
    Serial.print(payload);

    // Publica no Broker MQTT interno
    String topicoMensagem = "Mensagem " + String(numeroMonitoramento);
    broker.publish(topicoMensagem.c_str(), payload.c_str());

    numeroMonitoramento++;
  }

  // Controle continuo e nao bloqueante dos LEDs no Estagio 3 (>= 30,0 ppm)
  if (alertaCritico) {
    if (millis() - ultimoPisca >= intervaloPisca) {
      ultimoPisca = millis();
      estadoLeds = !estadoLeds;
      digitalWrite(LED_ALERTA_1, estadoLeds);
      digitalWrite(LED_ALERTA_2, estadoLeds);
    }
  }
}