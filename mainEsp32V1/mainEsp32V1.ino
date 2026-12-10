/*
  ESP32-WROOM-32 Controlador Central Omni (3 Motores via 2x L9110S)
  Todo o controle (deadzone, ganhos, turbo, cinematica omni e escala RPM)
  fica no ESP32. O Python envia apenas os eixos brutos do controle.

  - M1 = GPIO 16 e 17 (300 RPM)
  - M2 = GPIO 21 e 22 (300 RPM)
  - M3 = GPIO 18 e 19 (100 RPM)

  Comandos UDP na porta 4210:
    J,lx,ly,rx,turbo -> eixos (-1.0 a 1.0) e turbo (0 ou 1)
    M,v1,v2,v3       -> velocidades diretas (-1.0 a 1.0), opcional
    P                -> parada imediata
    R                -> libera parada
*/

#include <WiFi.h>
#include <WiFiUdp.h>
#include <math.h>

const char* WIFI_SSID = "realme";
const char* WIFI_PASS = "joystick";
const unsigned int UDP_PORT = 4210;

struct MotorPins { int ia; int ib; int chIa; int chIb; };

// M1 = GPIO 16 e 17 (300 RPM)
// M2 = GPIO 21 e 22 (300 RPM)
// M3 = GPIO 18 e 19 (100 RPM)
MotorPins motors[3] = {
  {16, 17, 0, 1},
  {21, 22, 2, 3},
  {18, 19, 4, 5}
};

bool invert[3] = {false, true, false};

// Ajuste fino de velocidade no ESP32: motores de 300 RPM reduzidos vs 100 RPM
float motorScale[3] = {0.35f, 0.35f, 1.00f};

// Parâmetros de controle centralizados no ESP32
const float DEADZONE     = 0.08f;
const float SPEED_NORMAL = 0.55f;
const float SPEED_TURBO  = 0.90f;
const float ROT_GAIN     = 0.65f;

// Ângulos das rodas omni (radianos)
const float WHEEL_ANGLES[3] = {
  60.0f  * (float)M_PI / 180.0f,   // M1 frente
  300.0f * (float)M_PI / 180.0f,   // M2 frente
  180.0f * (float)M_PI / 180.0f    // M3 traseira
};

const int PWM_FREQ = 2000;
const int PWM_BITS = 8;
const int MIN_PWM  = 70;
const unsigned long CMD_TIMEOUT_MS = 300;

WiFiUDP udp;
unsigned long lastCmdTime = 0;
bool stopped = true;
char packetBuf[128];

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

float applyDeadzone(float v) {
  float av = fabsf(v);
  if (av < DEADZONE) return 0.0f;
  float s = (av - DEADZONE) / (1.0f - DEADZONE);
  return (v > 0.0f) ? s : -s;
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

void applyJoystick(float lx, float ly, float rx, bool turbo) {
  float vx = applyDeadzone(ly);
  float vy = -applyDeadzone(lx);
  float w  = -applyDeadzone(rx) * ROT_GAIN;
  float gain = turbo ? SPEED_TURBO : SPEED_NORMAL;

  vx *= gain;
  vy *= gain;
  w  *= gain;

  float raw[3];
  float maxAbs = 1.0f;
  for (int i = 0; i < 3; i++) {
    float a = WHEEL_ANGLES[i];
    raw[i] = -sinf(a) * vx + cosf(a) * vy + w;
    float av = fabsf(raw[i]);
    if (av > maxAbs) maxAbs = av;
  }

  stopped = false;
  lastCmdTime = millis();
  for (int i = 0; i < 3; i++) {
    setMotorRaw(i, raw[i] / maxAbs);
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

  // Formato J,lx,ly,rx,turbo (controle bruto vindo do Python)
  if (line.startsWith("J,") || line.startsWith("j,")) {
    int p1 = line.indexOf(',', 2);
    int p2 = (p1 > 0) ? line.indexOf(',', p1 + 1) : -1;
    int p3 = (p2 > 0) ? line.indexOf(',', p2 + 1) : -1;
    int p4 = (p3 > 0) ? line.indexOf(',', p3 + 1) : -1;

    if (p1 > 0 && p2 > 0 && p3 > 0) {
      float lx = line.substring(2, p1).toFloat();
      float ly = line.substring(p1 + 1, p2).toFloat();
      float rx = line.substring(p2 + 1, p3).toFloat();
      int turboInt = (p4 > 0) ? line.substring(p4 + 1).toInt()
                              : line.substring(p3 + 1).toInt();
      applyJoystick(lx, ly, rx, turboInt != 0);
    }
    return;
  }

  // Formato direto M,v1,v2,v3 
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