#include <Arduino.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>
#include <ezTime.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <Bounce2.h>
#include <PubSubClient.h>

Timezone sp;

Bounce botaozinho = Bounce();

// LCD 20x4 I2C
LiquidCrystal_I2C lcd(0x27, 20, 4);

// Configuracao do teclado 4x3
const byte LINHAS = 4;
const byte COLUNAS = 3;

const char *mqtt_client_id = "senai134_esp_leticia";
const char *mqtt_server = "broker.emqx.io";
const int mqtt_port = 1883;

const char *TOPIC_ALERTA = "medsafe/idoso/alerta";
const char *TOPIC_HORA = "medsafe/idoso/hora";
const char *TOPIC_CONFIRM = "medsafe/pulseira/confirmacao";
const char *TOPIC_STATUS = "medsafe/idoso/status";

// Variaveis
int LED = 4;
int pinBotao = 5;

int pinBuzzer = 19;
const int canalBuzzer = 0;                // canal LEDC de 0 a 15
unsigned long ultimoToque = 0;            // marca quando o buzzer trocou de estado
const unsigned long tempoLigado = 500;    // ms tocando
const unsigned long tempoDesligado = 500; // ms em silêncio
bool buzzerLigado = false;

String horarioAtual;
String horaDigitado = "";
String periodoDigitado = "";
String estagio = "0";
String hora;

bool config = false;
bool alarmeConfigurado = false;
bool despertar = false;
bool alteraLcd = false;
bool medicRetirado = false;

// Controle do botao
bool botaoPressionado = false;
bool configuracaoIniciada = false;

// JSON
JsonDocument doc;

// Millis
unsigned long intervalo = 3000;

// WiFi
void conexaoWifi();
void reconexaoWifi();

void conectaMqtt();
void retornoMqtt(char *topic, byte *payload, unsigned int lenght);

const char *SSID = "SENAI EDUCACIONAL";
const char *SENHA = "info@134";

const unsigned long tempoEsperaConexao = 10000;
const unsigned long tempoEsperaReconexao = 5000;

WiFiClient espClient;
PubSubClient client(espClient);

char teclas[LINHAS][COLUNAS] = {
    {'1', '2', '3'},
    {'4', '5', '6'},
    {'7', '8', '9'},
    {'*', '0', '#'}};

// Pinos do ESP32
byte pinosLinhas[LINHAS] = {27, 26, 25, 33};
byte pinosColunas[COLUNAS] = {13, 12, 14};

Keypad teclado = Keypad(
    makeKeymap(teclas),
    pinosLinhas,
    pinosColunas,
    LINHAS,
    COLUNAS);

void setup()
{
  Serial.begin(115200);
  digitalWrite(LED, OUTPUT);

  // Configuracao do botao
  botaozinho.attach(pinBotao, INPUT_PULLUP);
  botaozinho.interval(25);

  ledcSetup(canalBuzzer, 500, 8);        // canal, frequência (Hz), resolução (bits)
  ledcAttachPin(pinBuzzer, canalBuzzer); // liga o pino ao canal
  ledcWrite(canalBuzzer, 0);             // começa desligado

  conexaoWifi();

  waitForSync();

  sp.setLocation("America/Sao_Paulo");

  hora = (sp.dateTime("H:i"));

  doc["H"] = hora;

  client.setServer(mqtt_server, mqtt_port);
  client.setCallback(retornoMqtt);

  // Inicializa LCD
  lcd.init();
  lcd.backlight();

  Serial.print("MEDSAFE TESTE");
  Serial.print("Digite algo:");
}

void loop()
{
  reconexaoWifi();

  client.loop();

  if (!client.connected())
  {
    conectaMqtt();
  }

  botaozinho.update();

  unsigned long tempoAtual = millis();
  unsigned long tempoAnterior = 0;

  char tecla = teclado.getKey();

  // CONTROLE DO BOTAO
  // Apertar e soltar antes de 2 segundos: reinicia
  // Segurar por 2 segundos: entra na configuracao

  if (botaozinho.fell())
  {
    botaoPressionado = true;
    configuracaoIniciada = false;

    if (despertar)
    {
      despertar = false;
      ledcWrite(canalBuzzer, 0); // silêncio

      Serial.println("Alarme desligado!");
    }
  }

  if (botaoPressionado && botaozinho.read() == 0)
  {
    // Se segurar por 2 segundos, entra na configuracao
    if (botaozinho.currentDuration() >= 2000 && configuracaoIniciada == false)
    {
      lcd.clear();
      config = true;
      alteraLcd = true;

      configuracaoIniciada = true;
      horaDigitado = "";
      periodoDigitado = "";

      Serial.println("Modo de configuracao ativado!");
    }
  }

  // if (botaozinho.rose())
  // {
  //   if (botaoPressionado && configuracaoIniciada == false)
  //   {
  //     delay(100);
  //   }

  //   botaoPressionado = false;
  // }

  if (despertar)
  {
    unsigned long agora = millis();
    unsigned long espera = 500;
    
    if (agora - ultimoToque >= espera)
    {
      ultimoToque = agora;
      buzzerLigado = !buzzerLigado;

      if (buzzerLigado)
      {
        ledcWrite(canalBuzzer, 40); // toca
      }
      else
      {
        ledcWrite(canalBuzzer, 0); // silêncio
      }
    }
  }
  else
  {
    buzzerLigado = false;
    ledcWrite(canalBuzzer, 0);
  }

  if (medicRetirado)
  {
    ledcWriteTone(canalBuzzer, 1000); // tom 1 (grave)
    ledcWrite(canalBuzzer, 15);       // volume baixo
    delay(500);

    ledcWriteTone(canalBuzzer, 2000); // tom 2 (agudo)
    ledcWrite(canalBuzzer, 15);
    delay(500);

    ledcWrite(canalBuzzer, 0); // para
    medicRetirado = false;     // consome o evento: toca uma vez só
  }

  // CONFIGURACAO DO HORARIO E INTERVALO
  if (config == true)
  {
    if (estagio == "0")
    {
      if (tecla)
      {
        if (tecla >= '0' && tecla <= '9')
        {
          alteraLcd = true;

          if (horaDigitado.length() < 2)
          {
            horaDigitado += tecla;

            lcd.setCursor(0, 2);
            lcd.print("                    ");
          }
          else
          {
            Serial.print("ERRO, DIGITE NOVAMENTE");

            horaDigitado = "";

            lcd.setCursor(15, 1);
            lcd.print("   ");

            lcd.setCursor(0, 2);
            lcd.print("ERRO DIGITE DE NOVO!");
          }
        }

        Serial.print("Tecla pressionada: ");
        Serial.print(tecla);
        Serial.print(" - Digitado: ");
        Serial.print(horaDigitado);
        Serial.print(" - Tamanho: ");
        Serial.println(horaDigitado.length());

        if (tecla == '*')
        {
          horaDigitado = "";

          alteraLcd = true;
        }

        else if (tecla == '#')
        {
          if (horaDigitado.length() == 2)
          {
            // VALIDACAO DE HORARIO 24 HORAS
            int horaValidar = horaDigitado.toInt();

            if (horaValidar >= 0 && horaValidar <= 23)
            {
              Serial.print("Alarme: ");
              Serial.println(horaDigitado);

              doc["hora"] = horaDigitado;

              // Passa para a etapa do intervalo
              estagio = "1";

              alteraLcd = true;

              // Impede o mesmo # de confirmar o intervalo
              tecla = ' ';
            }
            else
            {
              Serial.println("Horario invalido!");

              horaDigitado = "";

              lcd.setCursor(15, 1);
              lcd.print("  ");

              lcd.setCursor(0, 2);
              lcd.print("Horario invalido!   ");

              // Continua na etapa de horario
              tecla = ' ';
            }
          }
          else
          {
            lcd.setCursor(0, 2);
            lcd.print("Digite 2 numeros!   ");

            tecla = ' ';
          }
        }
      }
    }

    if (estagio == "1")
    {
      if (tecla)
      {
        if (tecla >= '0' && tecla <= '9')
        {
          alteraLcd = true;

          if (periodoDigitado.length() < 2)
          {
            periodoDigitado += tecla;

            lcd.setCursor(0, 3);
            lcd.print("                    ");
          }
          else
          {
            Serial.print("ERRO, DIGITE NOVAMENTE");

            periodoDigitado = "";

            lcd.setCursor(12, 2);
            lcd.print("   ");

            lcd.setCursor(0, 3);
            lcd.print("ERRO DIGITE DE NOVO!");
          }
        }

        Serial.print("Tecla pressionada: ");
        Serial.print(tecla);
        Serial.print(" - Digitado: ");
        Serial.print(periodoDigitado);
        Serial.print(" - Tamanho: ");
        Serial.println(periodoDigitado.length());

        if (tecla == '*')
        {
          periodoDigitado = "";

          alteraLcd = true;
        }

        else if (tecla == '#')
        {
          alteraLcd = true;

          Serial.println("Confirmado:");

          doc["periodo"] = periodoDigitado;

          String stringJson;

          serializeJson(doc, stringJson);

          client.publish(TOPIC_HORA, stringJson.c_str());

          Serial.print("Valor: ");
          Serial.println(periodoDigitado);

          // Finaliza a configuracao
          config = false;
        }
      }
    }
  }

  if (alteraLcd)
  {
    if (config)
    {
      lcd.setCursor(0, 0);
      lcd.print("Configure o horario");

      if (estagio == "0")
      {
        lcd.setCursor(0, 1);
        lcd.print("Digite a hora:");
      }
    }

    if (estagio == "0")
    {
      if (tecla)
      {
        lcd.setCursor(15, 1);
        lcd.print(horaDigitado);

        if (tecla == '*')
        {
          lcd.setCursor(15, 1);
          lcd.print("  ");
        }

        if (tecla == '#')
        {
          lcd.setCursor(0, 1);
          lcd.print("Hora Confirmada:");
          lcd.print(horaDigitado);
        }
      }
    }

    if (estagio == "1")
    {
      lcd.setCursor(0, 1);
      lcd.print("Hora Confirmada:");
      lcd.print(horaDigitado);

      lcd.setCursor(0, 2);
      lcd.print("Intervalo:");

      if (tecla)
      {
        lcd.setCursor(11, 2);
        lcd.print(periodoDigitado);

        if (tecla == '*')
        {
          lcd.setCursor(11, 2);
          lcd.print("  ");
        }

        if (tecla == '#')
        {
          lcd.setCursor(0, 2);
          lcd.print("Periodo Salvo: ");
          lcd.print(periodoDigitado);
        }
      }
    }

    alteraLcd = false;

    if (config == false && estagio == "1")
    {
      estagio = "0";
    }
  }
}

void conexaoWifi()
{
  Serial.printf("Conectando ao wifi: %s", SSID);

  WiFi.begin(SSID, SENHA);

  unsigned long tempoInicialWifi = millis();

  while (WiFi.status() != WL_CONNECTED)
  {
    Serial.print(".");
    delay(500);
  }

  if (WiFi.status() == WL_CONNECTED)
  {
    Serial.println("WIFI conectado com sucesso");

    Serial.print("Endereco de IP: ");
    Serial.println(WiFi.localIP());
  }
  else
  {
    Serial.println("falha ao se conectar");
  }
}

void reconexaoWifi()
{
  unsigned long tempoAtual = millis();
  unsigned long tempoUltimaConexao = 0;

  if (tempoAtual - tempoUltimaConexao > tempoEsperaConexao)
  {
    if (WiFi.status() != WL_CONNECTED)
    {
      Serial.println("Conexao wifi perdida");

      conexaoWifi();
    }

    tempoUltimaConexao = tempoAtual;
  }
}

void conectaMqtt()
{
  while (!client.connected())
  {
    Serial.println("Conectando ao mqtt");

    if (client.connect(mqtt_client_id))
    {
      Serial.println("Conectado");

      client.subscribe(TOPIC_ALERTA);
    }
    else
    {
      Serial.println("Falha ao se conectar");

      Serial.println(client.state());

      Serial.println("Tentando novamente");

      delay(5000);
    }
  }
}

void retornoMqtt(char *topic, byte *payload, unsigned int lenght)
{
  Serial.print("Mensagem recebida em ");
  Serial.print(topic);
  Serial.print(": ");

  String msgRecebida = "";

  for (int i = 0; i < lenght; i++)
  {
    msgRecebida += (char)payload[i];
  }

  Serial.println(msgRecebida);

  JsonDocument doc;

  DeserializationError erro = deserializeJson(doc, msgRecebida);

  if (doc["tipo"] == "HORARIO_MEDICAMENTO")
  {
    despertar = true;
    Serial.println("Despertar");
  }

  if (doc["tipo"] == "ALTERACAO_SENSOR" && doc["mensagem"] == "Medicamento ausente")
  {
    medicRetirado = true;
  }
}