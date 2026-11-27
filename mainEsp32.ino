/*
  ESP32-WROOM-32 Receptor UDP Leve (Wi-Fi da casa)
  Apenas recebe comandos e controla os 3 motores via 2x L9110S.
  Comandos UDP na porta 4210:s
    M,v1,v2,v3   -> velocidades (-1.0 a 1.0) já calculadas no PC
    P            -> parada imediata
    R            -> libera parada
*/

#include <WiFi.h>
#include <WiFiUdp.h>

const char* WIFI_SSID = "realme";
const char* WIFI_PASS = "joystick";
const unsigned int UDP_PORT = 4210;

struct MotorPins { int ia; int ib; int chIa; int chIb; };

// M1 = GPIO 25 e 26 (300 RPM) | M2 = GPIO 27 e 14 | M3 = GPIO 32 e 33
MotorPins motors[3] = {
  {25, 26, 0, 1},
  {27, 14, 2, 3},
  {32, 33, 4, 5}
};

bool invert[3] = {false, false, false};

// Redução do motor M1 (300 RPM) para equilibrar com os demais
float motorScale[3] = {0.50f, 1.00f, 1.00f};

const int PWM_FREQ = 20000;
const int PWM_BITS = 8;
const int MIN_PWM  = 70;
const unsigned long CMD_TIMEOUT_MS = 300;

WiFiUDP udp;
unsigned long lastCmdTime = 0;
bool stopped = true;
char packetBuf[96];

void pwmBegin(int pin, int ch) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(pin, PWM_FREQ, PWM_BITS);
#else
  ledcSetup(ch, PWM_FREQ, PWM_BITS);
  ledcAttachPin(pin, ch);
#endif
}

void pwmWrite(int pin, int ch, int duty) {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(pin, duty);
#else
  ledcWrite(ch, duty);
#endif
}

void setMotorRaw(int i, float speed) {
  if (stopped) {
    pwmWrite(motors[i].ia, motors[i].chIa, 0);
    pwmWrite(motors[i].ib, motors[i].chIb, 0);
    return;
  }

  float s = speed * motorScale[i];
  if (invert[i]) s = -s;
  s = constrain(s, -1.0f, 1.0f);

  int duty = (int)(fabsf(s) * 255.0f);
  if (fabsf(s) < 0.03f) duty = 0;
  else if (duty < MIN_PWM) duty = MIN_PWM;

  MotorPins &m = motors[i];
  if (s > 0.03f && duty > 0) {
    pwmWrite(m.ia, m.chIa, duty);
    pwmWrite(m.ib, m.chIb, 0);
  } else if (s < -0.03f && duty > 0) {
    pwmWrite(m.ia, m.chIa, 0);
    pwmWrite(m.ib, m.chIb, duty);
  } else {
    pwmWrite(m.ia, m.chIa, 0);
    pwmWrite(m.ib, m.chIb, 0);
  }
}

void stopAll() {
  stopped = true;
  for (int i = 0; i < 3; i++) {
    pwmWrite(motors[i].ia, motors[i].chIa, 0);
    pwmWrite(motors[i].ib, motors[i].chIb, 0);
  }
}

void handleLine(const char* rawLine) {
  String line(rawLine);
  line.trim();
  if (line.length() == 0) return;

  if (line.equalsIgnoreCase("P") || line.equalsIgnoreCase("S")) {
    stopAll();
    return;
  }

  if (line.equalsIgnoreCase("R")) {
    stopped = false;
    lastCmdTime = millis();
    return;
  }

  if (line.startsWith("M,") || line.startsWith("m,")) {
    int p1 = line.indexOf(',', 2);
    int p2 = (p1 > 0) ? line.indexOf(',', p1 + 1) : -1;
    if (p1 > 0 && p2 > 0) {
      float v1 = line.substring(2, p1).toFloat();
      float v2 = line.substring(p1 + 1, p2).toFloat();
      float v3 = line.substring(p2 + 1).toFloat();

      stopped = false;
      lastCmdTime = millis();
      setMotorRaw(0, v1);
      setMotorRaw(1, v2);
      setMotorRaw(2, v3);
    }
  }
}

void setup() {
  Serial.begin(115200);

  for (int i = 0; i < 3; i++) {
    pwmBegin(motors[i].ia, motors[i].chIa);
    pwmBegin(motors[i].ib, motors[i].chIb);
  }
  stopAll();

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Serial.print("Conectando ao Wi-Fi");
  while (WiFi.status() != WL_CONNECTED) {
    delay(400);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("Conectado! IP do ESP32: ");
  Serial.println(WiFi.localIP());

  udp.begin(UDP_PORT);
  Serial.printf("Escutando UDP na porta %u\n", UDP_PORT);
}

void loop() {
  int packetSize = udp.parsePacket();
  if (packetSize > 0) {
    int len = udp.read(packetBuf, sizeof(packetBuf) - 1);
    if (len > 0) {
      packetBuf[len] = '\0';
      handleLine(packetBuf);
    }
  }

  if (!stopped && (millis() - lastCmdTime > CMD_TIMEOUT_MS)) {
    stopAll();
  }
}