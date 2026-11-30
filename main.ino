/*
 * CyberCat C3 - Статичный робот-кот на ESP32-C3
 * С Wi-Fi, NTP синхронизацией и веб-интерфейсом настройки
 * 
 * Подключение:
 * - OLED I2C (SSD1306): SDA -> GPIO5, SCL -> GPIO4
 * - Пассивный speaker:  GPIO2
 * - Touch-сенсор (нос): GPIO3
 */

#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <math.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <time.h>

// ============ КОНСТАНТЫ ============
#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_RESET    -1
#define OLED_ADDRESS  0x3C

#define SPEAKER_PIN   2
#define TOUCH_PIN     3

// FPS контроль
const unsigned long FRAME_INTERVAL_US = 33000; // ~30 FPS

// Тайминги
const unsigned long BLINK_DURATION_MS    = 1000;
const unsigned long LOOK_INTERVAL_MS     = 2500;
const unsigned long SLEEP_TIMEOUT_MS     = 120000;
const unsigned long MEOW_MIN_INTERVAL_MS = 25000;
const unsigned long MEOW_MAX_INTERVAL_MS = 60000;
const unsigned long PURR_DURATION_MS     = 4000;
const unsigned long TRANSITION_MS        = 400;
const unsigned long LONG_PRESS_MS        = 3000; // Долгое нажатие для входа в режим настройки

// NTP
const char* NTP_SERVER = "pool.ntp.org";
const long GMT_OFFSET_SEC = 3 * 3600; // UTC+3 (Москва)
const int DAYLIGHT_OFFSET_SEC = 0;

// ============ СОСТОЯНИЯ ============
enum CatState {
  STATE_WAKE_UP,
  STATE_IDLE,
  STATE_PURRING,
  STATE_MEOWING,
  STATE_FALLING_ASLEEP,
  STATE_SLEEPING,
  STATE_WIFI_SETUP  // Режим настройки Wi-Fi
};

// ============ СТРУКТУРЫ ============
struct Eye {
  float pupilSize;
  float pupilX;
  float pupilY;
  float eyelidPos;
};

struct EyeTarget {
  float pupilSize;
  float pupilX;
  float pupilY;
  float eyelidPos;
};

// ============ ГЛОБАЛЬНЫЕ ПЕРЕМЕННЫЕ ============
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, OLED_RESET);
WebServer server(80);
Preferences preferences;

CatState currentState = STATE_WAKE_UP;

Eye leftEye  = {1.0, 0.0, 0.0, 1.0};
Eye rightEye = {1.0, 0.0, 0.0, 1.0};

EyeTarget targetLeft  = {1.0, 0.0, 0.0, 0.0};
EyeTarget targetRight = {1.0, 0.0, 0.0, 0.0};

unsigned long lastFrameTime   = 0;
unsigned long blinkStartTime  = 0;
unsigned long lastLookChange  = 0;
unsigned long lastInteraction = 0;
unsigned long lastMeowTime    = 0;
unsigned long nextMeowDelay   = 0;
unsigned long stateStartTime  = 0;
unsigned long transitionStart = 0;
unsigned long touchStartTime  = 0;

bool isBlinking = false;
bool isTransitioning = false;

Eye startLeft, startRight;

int touchBaseline = 0;
int touchThreshold = 30;

// Wi-Fi переменные
String wifiSSID = "";
String wifiPassword = "";
bool wifiConnected = false;
unsigned long lastNTPSync = 0;
const unsigned long NTP_SYNC_INTERVAL = 3600000; // Синхронизация каждый час

// ============ УТИЛИТЫ ============
float myLerp(float a, float b, float t) {
  return a + (b - a) * t;
}

float easeInOutCubic(float t) {
  return t < 0.5 ? 4 * t * t * t : 1 - pow(-2 * t + 2, 3) / 2;
}

float clampFloat(float v, float minV, float maxV) {
  if (v < minV) return minV;
  if (v > maxV) return maxV;
  return v;
}

// ============ WI-FI И NTP ============
void connectToWiFi() {
  if (wifiSSID == "") {
    Serial.println("No WiFi credentials saved");
    return;
  }
  
  Serial.printf("Connecting to WiFi: %s\n", wifiSSID.c_str());
  WiFi.begin(wifiSSID.c_str(), wifiPassword.c_str());
  
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\nWiFi connected!");
    Serial.print("IP: ");
    Serial.println(WiFi.localIP());
    wifiConnected = true;
    
    // Синхронизация NTP
    configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
    Serial.println("NTP configured");
  } else {
    Serial.println("\nWiFi connection failed!");
    wifiConnected = false;
  }
}

void startAPMode() {
  Serial.println("Starting AP mode...");
  WiFi.mode(WIFI_AP);
  WiFi.softAP("CyberCat-Setup", "12345678");
  
  Serial.print("AP IP: ");
  Serial.println(WiFi.softAPIP());
  
  // Настройка веб-сервера
  server.on("/", handleRoot);
  server.on("/save", handleSave);
  server.on("/scan", handleScan);
  server.begin();
  
  Serial.println("Web server started");
}

void handleRoot() {
  String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'><title>CyberCat Setup</title>";
  html += "<style>body{font-family:Arial;margin:20px;background:#1a1a1a;color:#fff;}";
  html += "input,button{padding:10px;margin:5px;font-size:16px;}";
  html += "button{background:#4CAF50;color:white;border:none;cursor:pointer;}";
  html += "button:hover{background:#45a049;}</style></head><body>";
  html += "<h1>🐱 CyberCat Wi-Fi Setup</h1>";
  html += "<form action='/save' method='POST'>";
  html += "<label>SSID:</label><br>";
  html += "<input type='text' name='ssid' value='" + wifiSSID + "' required><br>";
  html += "<label>Password:</label><br>";
  html += "<input type='password' name='password' value='" + wifiPassword + "' required><br>";
  html += "<button type='submit'>Save & Connect</button>";
  html += "</form>";
  html += "<br><button onclick=\"location.href='/scan'\">Scan Networks</button>";
  html += "</body></html>";
  
  server.send(200, "text/html", html);
}

void handleSave() {
  if (server.hasArg("ssid") && server.hasArg("password")) {
    wifiSSID = server.arg("ssid");
    wifiPassword = server.arg("password");
    
    // Сохраняем в Preferences
    preferences.begin("wifi", false);
    preferences.putString("ssid", wifiSSID);
    preferences.putString("password", wifiPassword);
    preferences.end();
    
    String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'>";
    html += "<meta http-equiv='refresh' content='3;url=/'>";
    html += "<style>body{font-family:Arial;margin:20px;background:#1a1a1a;color:#fff;}</style>";
    html += "</head><body><h1>✅ Saved!</h1><p>Connecting to " + wifiSSID + "...</p>";
    html += "<p>Redirecting...</p></body></html>";
    
    server.send(200, "text/html", html);
    
    // Перезагрузка через 2 секунды
    delay(2000);
    ESP.restart();
  }
}

void handleScan() {
  int n = WiFi.scanNetworks();
  String html = "<!DOCTYPE html><html><head><meta charset='UTF-8'>";
  html += "<style>body{font-family:Arial;margin:20px;background:#1a1a1a;color:#fff;}";
  html += "a{color:#4CAF50;text-decoration:none;display:block;padding:5px;}</style>";
  html += "</head><body><h1>📡 Available Networks</h1>";
  
  if (n == 0) {
    html += "<p>No networks found</p>";
  } else {
    for (int i = 0; i < n; i++) {
      html += "<a href='/?ssid=" + WiFi.SSID(i) + "'>" + WiFi.SSID(i) + " (" + WiFi.RSSI(i) + " dBm)</a>";
    }
  }
  
  html += "<br><a href='/'>← Back</a></body></html>";
  server.send(200, "text/html", html);
  WiFi.scanDelete();
}

void syncNTP() {
  if (!wifiConnected) return;
  
  unsigned long now = millis();
  if (now - lastNTPSync > NTP_SYNC_INTERVAL) {
    configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, NTP_SERVER);
    lastNTPSync = now;
    Serial.println("NTP synced");
  }
}

String getFormattedTime() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    return "--:--";
  }
  
  char timeStr[6];
  snprintf(timeStr, sizeof(timeStr), "%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
  return String(timeStr);
}

String getFormattedDate() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo)) {
    return "--.--";
  }
  
  char dateStr[6];
  snprintf(dateStr, sizeof(dateStr), "%02d.%02d", timeinfo.tm_mday, timeinfo.tm_mon + 1);
  return String(dateStr);
}

// ============ ЦЕЛИ ДЛЯ СОСТОЯНИЙ ============
void setTargetForState(CatState state, EyeTarget &left, EyeTarget &right) {
  switch (state) {
    case STATE_IDLE:
    case STATE_WAKE_UP:
      left  = {1.0, 0.0, 0.0, 0.0};
      right = {1.0, 0.0, 0.0, 0.0};
      break;
    case STATE_PURRING:
      left  = {0.6, 0.0, 0.0, 0.55};
      right = {0.6, 0.0, 0.0, 0.55};
      break;
    case STATE_MEOWING:
      left  = {1.2, 0.0, 0.0, 0.0};
      right = {1.2, 0.0, 0.0, 0.0};
      break;
    case STATE_FALLING_ASLEEP:
    case STATE_SLEEPING:
      left  = {0.3, 0.0, 0.0, 1.0};
      right = {0.3, 0.0, 0.0, 1.0};
      break;
    case STATE_WIFI_SETUP:
      left  = {0.8, 0.0, 0.0, 0.3}; // Прищуренные глаза (концентрация)
      right = {0.8, 0.0, 0.0, 0.3};
      break;
  }
}

void startTransition(CatState newState) {
  currentState = newState;
  stateStartTime = millis();
  transitionStart = millis();
  isTransitioning = true;
  startLeft.pupilSize  = leftEye.pupilSize;
  startLeft.pupilX     = leftEye.pupilX;
  startLeft.pupilY     = leftEye.pupilY;
  startLeft.eyelidPos  = leftEye.eyelidPos;
  startRight.pupilSize = rightEye.pupilSize;
  startRight.pupilX    = rightEye.pupilX;
  startRight.pupilY    = rightEye.pupilY;
  startRight.eyelidPos = rightEye.eyelidPos;
  
  setTargetForState(newState, targetLeft, targetRight);
}

// ============ ОБНОВЛЕНИЕ АНИМАЦИИ ============
void updateTransition(unsigned long now) {
  if (!isTransitioning) return;
  
  float elapsed = (float)(now - transitionStart);
  float t = clampFloat(elapsed / TRANSITION_MS, 0.0, 1.0);
  float eased = easeInOutCubic(t);
  
  leftEye.pupilSize  = myLerp(startLeft.pupilSize,  targetLeft.pupilSize,  eased);
  leftEye.pupilX     = myLerp(startLeft.pupilX,     targetLeft.pupilX,     eased);
  leftEye.pupilY     = myLerp(startLeft.pupilY,     targetLeft.pupilY,     eased);
  leftEye.eyelidPos  = myLerp(startLeft.eyelidPos,  targetLeft.eyelidPos,  eased);
  
  rightEye.pupilSize = myLerp(startRight.pupilSize, targetRight.pupilSize, eased);
  rightEye.pupilX    = myLerp(startRight.pupilX,    targetRight.pupilX,    eased);
  rightEye.pupilY    = myLerp(startRight.pupilY,    targetRight.pupilY,    eased);
  rightEye.eyelidPos = myLerp(startRight.eyelidPos, targetRight.eyelidPos, eased);
  
  if (t >= 1.0) {
    isTransitioning = false;
  }
}

// ============ УПРОЩЕННОЕ МОРГАНИЕ ============
enum BlinkPhase { BLINK_NONE, BLINK_CLOSING, BLINK_CLOSED, BLINK_OPENING };
BlinkPhase blinkPhase = BLINK_NONE;
unsigned long phaseStartTime = 0;
unsigned long nextBlinkTime = 0;   // <-- таймер следующего моргания
float currentEyelid = 0.0;

void updateBlink(unsigned long now) {
  if (currentState != STATE_IDLE && 
      currentState != STATE_PURRING && 
      currentState != STATE_MEOWING &&
      currentState != STATE_WIFI_SETUP) {
    return;
  }
  
  // Моргаем по таймеру: раз в 2-5 секунд
  if (blinkPhase == BLINK_NONE && !isTransitioning) {
    if (now >= nextBlinkTime) {
      blinkPhase = BLINK_CLOSING;
      phaseStartTime = now;
      nextBlinkTime = now + random(2000, 5000); // следующее моргание
    }
  }
  
  switch (blinkPhase) {
    case BLINK_CLOSING: {
      currentEyelid = (now - phaseStartTime) / 100.0;
      if (currentEyelid >= 1.0) {
        currentEyelid = 1.0;
        blinkPhase = BLINK_CLOSED;
        phaseStartTime = now;
      }
      break;
    }
    case BLINK_CLOSED: {
      if (now - phaseStartTime > 50) {
        blinkPhase = BLINK_OPENING;
        phaseStartTime = now;
      }
      break;
    }
    case BLINK_OPENING: {
      currentEyelid = 1.0 - (now - phaseStartTime) / 100.0;
      if (currentEyelid <= 0.0) {
        currentEyelid = 0.0;
        blinkPhase = BLINK_NONE;
      }
      break;
    }
    case BLINK_NONE:
    default:
      currentEyelid = 0.0;
      break;
  }
}




void updateEyeMovement(unsigned long now) {
  // Движение зрачков в бодрствующих состояниях + Wi-Fi настройка
  if (currentState != STATE_IDLE && 
      currentState != STATE_PURRING &&
      currentState != STATE_WIFI_SETUP) return;  // ← Добавили
  if (isTransitioning) return;
  
  if (now - lastLookChange > LOOK_INTERVAL_MS) {
    targetLeft.pupilX  = (random(-40, 41)) / 100.0;
    targetLeft.pupilY  = (random(-25, 26)) / 100.0;
    targetRight.pupilX = targetLeft.pupilX;
    targetRight.pupilY = targetLeft.pupilY;
    lastLookChange = now;
  }
  
  float moveSpeed = 0.08;
  leftEye.pupilX  = myLerp(leftEye.pupilX,  targetLeft.pupilX,  moveSpeed);
  leftEye.pupilY  = myLerp(leftEye.pupilY,  targetLeft.pupilY,  moveSpeed);
  rightEye.pupilX = myLerp(rightEye.pupilX, targetRight.pupilX, moveSpeed);
  rightEye.pupilY = myLerp(rightEye.pupilY, targetRight.pupilY, moveSpeed);
}

void updateBreathing(unsigned long now) {
  // Дыхание в бодрствующих состояниях + Wi-Fi настройка
  if (currentState != STATE_IDLE && 
      currentState != STATE_SLEEPING &&
      currentState != STATE_WIFI_SETUP) return;  // ← Добавили
  if (isTransitioning) return;
  
  float breath = sin(now / 1500.0) * 0.04;
  leftEye.pupilSize  = targetLeft.pupilSize + breath;
  rightEye.pupilSize = targetRight.pupilSize + breath;
}

// ============ ЗВУКИ ============
unsigned long purrToggleTime = 0;
bool purrState = false;

void updatePurrSound(unsigned long now) {
  if (currentState != STATE_PURRING) {
    if (purrState) {
      noTone(SPEAKER_PIN);
      purrState = false;
    }
    return;
  }
  
  if (now - purrToggleTime > (purrState ? 80 : 60)) {
    purrState = !purrState;
    if (purrState) {
      tone(SPEAKER_PIN, 38 + random(-3, 4));
    } else {
      noTone(SPEAKER_PIN);
    }
    purrToggleTime = now;
  }
}

unsigned long meowStartTime = 0;
bool meowPlaying = false;
const unsigned long MEOW_DURATION_MS = 500;

void startMeow() {
  meowPlaying = true;
  meowStartTime = millis();
}

void updateMeowSound(unsigned long now) {
  if (!meowPlaying) return;
  
  unsigned long elapsed = now - meowStartTime;
  if (elapsed >= MEOW_DURATION_MS) {
    noTone(SPEAKER_PIN);
    meowPlaying = false;
    return;
  }
  
  float progress = (float)elapsed / MEOW_DURATION_MS;
  int freq;
  
  if (progress < 0.2) {
    freq = 400 + (int)(progress / 0.2 * 300);
  } else if (progress < 0.7) {
    freq = 700 + (int)(sin((progress - 0.2) / 0.5 * PI) * 50);
  } else {
    freq = 700 - (int)((progress - 0.7) / 0.3 * 300);
  }
  
  tone(SPEAKER_PIN, freq);
}

// ============ УПРОЩЕННАЯ ОТРИСОВКА ГЛАЗА ============
void drawEye(int centerX, int centerY, const Eye &eye) {
  const int eyeRadius = 14;
  
  // 1. Контур глаза
  display.drawCircle(centerX, centerY, eyeRadius, SSD1306_WHITE);
  
  // 2. Реальная позиция века с учетом моргания
  float actualEyelid = eye.eyelidPos;
  if (blinkPhase != BLINK_NONE) {
    actualEyelid = currentEyelid;
  }
  
  // 3. Зрачок
  if (actualEyelid < 0.9) {
    int pupilRadius = (int)(5 * eye.pupilSize);
    if (pupilRadius < 1) pupilRadius = 1;
    
    int pupilOffsetX = (int)(eye.pupilX * 7);
    int pupilOffsetY = (int)(eye.pupilY * 5);
    int pupilX = centerX + pupilOffsetX;
    int pupilY = centerY + pupilOffsetY;
    
    int pupilW = max(1, pupilRadius / 2);
    int pupilH = pupilRadius;
    display.fillRect(pupilX - pupilW, pupilY - pupilH, pupilW * 2, pupilH * 2, SSD1306_WHITE);
  }
  
  // 4. Веко — расширенный прямоугольник (стирает и крайние пиксели окружности)
  if (actualEyelid > 0.05) {
    int eyelidHeight = (int)(eyeRadius * 2 * actualEyelid);
    int eyelidY = centerY - eyeRadius;
    
    // +3 к ширине и -1 к старту: покрывает оба края окружности
    display.fillRect(
      centerX - eyeRadius - 1, 
      eyelidY, 
      eyeRadius * 2 + 3, 
      eyelidHeight, 
      SSD1306_BLACK
    );
    
    // Белая линия века
    display.drawLine(
      centerX - eyeRadius + 2, 
      eyelidY + eyelidHeight, 
      centerX + eyeRadius - 2, 
      eyelidY + eyelidHeight, 
      SSD1306_WHITE
    );
  }
}

// ============ МОРГАНИЕ (ИСПРАВЛЕННОЕ) ============

String cachedTime = "16:22";
String cachedDate = "30.09";
unsigned long lastTimeUpdate = 0;
bool timeValid = false;

void updateTimeCache() {
  unsigned long now = millis();
  // Обновляем кэш раз в секунду, а не каждый кадр
  if (now - lastTimeUpdate < 1000) return;
  lastTimeUpdate = now;

  struct tm timeinfo;
  // Таймаут 10 мс вместо 1000 мс по умолчанию!
  if (getLocalTime(&timeinfo, 10)) {
    char buf[6];
    snprintf(buf, sizeof(buf), "%02d:%02d", timeinfo.tm_hour, timeinfo.tm_min);
    cachedTime = String(buf);
    snprintf(buf, sizeof(buf), "%02d.%02d", timeinfo.tm_mday, timeinfo.tm_mon + 1);
    cachedDate = String(buf);
    timeValid = true;
  }
}

void drawDateTime() {
  updateTimeCache();

  display.setTextSize(1);
  display.setTextColor(SSD1306_WHITE);

  // Дата слева
  display.setCursor(2, 2);
  display.print(cachedDate);

  // Время справа
  display.setCursor(90, 2);
  display.print(cachedTime);

  // Индикатор Wi-Fi
  if (wifiConnected) {
    display.fillRect(90, 2, 8, 6, SSD1306_WHITE);
  }
}

void drawFrame() {
  display.clearDisplay();
  
  // Дата и время
  drawDateTime();
  
  // Глаза
  drawEye(40, 24, leftEye);
  drawEye(88, 24, rightEye);
  
  // ZZZ во сне
  if (currentState == STATE_SLEEPING) {
    unsigned long now = millis();
    int zPhase = (now / 500) % 3;
    display.setCursor(105, 14 + zPhase * 3);
    display.print("z");
    if (zPhase >= 1) {
      display.setCursor(112, 9);
      display.print("z");
    }
  }
  
  // Индикатор Wi-Fi режима
  if (currentState == STATE_WIFI_SETUP) {
    display.setCursor(2, 55);
    display.setTextSize(1);
    display.print("WiFi not configured");
  }
  
  display.display();
}

// ============ ЛОГИКА СОСТОЯНИЙ ============
void updateStateMachine(unsigned long now) {
  int touchValue = touchRead(TOUCH_PIN);
  bool touched = (touchValue < touchThreshold);
  
  // Долгое нажатие для входа в режим настройки Wi-Fi
  if (touched) {
    if (touchStartTime == 0) {
      touchStartTime = now;
    } else if (now - touchStartTime > LONG_PRESS_MS) {
      // Вход в режим настройки Wi-Fi
      if (currentState != STATE_WIFI_SETUP) {
        startTransition(STATE_WIFI_SETUP);
        startAPMode();
      }
    }
    lastInteraction = now;
  } else {
    touchStartTime = 0;
  }
  
  switch (currentState) {
    case STATE_WAKE_UP:
      if (!isTransitioning) {
        currentState = STATE_IDLE;
        setTargetForState(STATE_IDLE, targetLeft, targetRight);
        stateStartTime = now;
        lastInteraction = now;
        lastMeowTime = now;
        nextMeowDelay = random(MEOW_MIN_INTERVAL_MS, MEOW_MAX_INTERVAL_MS);
      }
      break;
      
    case STATE_IDLE:
      if (touched && touchStartTime == 0) { // Короткое нажатие
        startTransition(STATE_PURRING);
      } else if (now - lastInteraction > SLEEP_TIMEOUT_MS) {
        startTransition(STATE_FALLING_ASLEEP);
      } else if (now - lastMeowTime > nextMeowDelay) {
        startTransition(STATE_MEOWING);
        startMeow();
      }
      break;
      
    case STATE_PURRING:
      if (now - stateStartTime > PURR_DURATION_MS) {
        startTransition(STATE_IDLE);
      } else if (touched && touchStartTime == 0) {
        stateStartTime = now;
      }
      break;
      
    case STATE_MEOWING:
      if (!isTransitioning && !meowPlaying) {
        lastMeowTime = now;
        nextMeowDelay = random(MEOW_MIN_INTERVAL_MS, MEOW_MAX_INTERVAL_MS);
        startTransition(STATE_IDLE);
      }
      break;
      
    case STATE_FALLING_ASLEEP:
      if (!isTransitioning) {
        currentState = STATE_SLEEPING;
        stateStartTime = now;
      }
      break;
      
    case STATE_SLEEPING:
      if (touched && touchStartTime == 0) {
        startTransition(STATE_WAKE_UP);
      }
      break;
      
    case STATE_WIFI_SETUP:
      server.handleClient();
      syncNTP();
      break;
  }
}

// ============ АВТОКАЛИБРОВКА TOUCH ============
void calibrateTouch() {
  long sum = 0;
  const int samples = 20;
  for (int i = 0; i < samples; i++) {
    sum += touchRead(TOUCH_PIN);
    delay(20);
  }
  touchBaseline = sum / samples;
  touchThreshold = touchBaseline - 25;
  Serial.printf("Touch baseline: %d, threshold: %d\n", touchBaseline, touchThreshold);
}

// ============ SETUP & LOOP ============
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("CyberCat C3 starting...");
  
  Wire.begin(5, 4);
  
  if (!display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS)) {
    Serial.println(F("SSD1306 init failed!"));
    while (true) delay(1000);
  }
  display.clearDisplay();
  display.display();
  
  pinMode(SPEAKER_PIN, OUTPUT);
  randomSeed(analogRead(0) ^ micros());
  
  // Загрузка Wi-Fi credentials
  preferences.begin("wifi", true);
  wifiSSID = preferences.getString("ssid", "");
  wifiPassword = preferences.getString("password", "");
  preferences.end();
  
  Serial.printf("WiFi SSID: %s\n", wifiSSID.c_str());
  
  // Подключение к Wi-Fi
  if (wifiSSID != "") {
    WiFi.mode(WIFI_STA);
    connectToWiFi();
  } else {
    Serial.println("First boot - starting AP mode");
    startAPMode();
    startTransition(STATE_WIFI_SETUP);
  }
  
  calibrateTouch();
  
  if (currentState != STATE_WIFI_SETUP) {
    startTransition(STATE_WAKE_UP);
  }
  
  lastFrameTime = micros();
  lastInteraction = millis();
  lastMeowTime = millis();
  nextMeowDelay = random(MEOW_MIN_INTERVAL_MS, MEOW_MAX_INTERVAL_MS);
  lastNTPSync = millis();
  
  Serial.println("Cat is alive!");
}

void loop() {
  unsigned long now = millis();
  unsigned long nowUs = micros();
  
  if (nowUs - lastFrameTime < FRAME_INTERVAL_US) {
    return;
  }
  lastFrameTime = nowUs;
  
  // Анимация работает ВСЕГДА, независимо от состояния
  updateStateMachine(now);
  updateTransition(now);
  updateBlink(now);
  updateEyeMovement(now);
  updateBreathing(now);
  updatePurrSound(now);
  updateMeowSound(now);
  
  // Wi-Fi сервер обрабатываем только в режиме настройки
  if (currentState == STATE_WIFI_SETUP) {
    server.handleClient();
    syncNTP();
  }
  
  drawFrame();
}
