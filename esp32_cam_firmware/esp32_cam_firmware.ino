#include <Arduino.h>
#include "esp_camera.h"
#include <WiFi.h>
#include <Wire.h>
#include <WebServer.h>

// ===========================
// Select camera model in board_config.h
// ===========================
#include "board_config.h"

// ===========================
// Enter your WiFi credentials
// ===========================
const char *ssid = "**********";
const char *password = "**********";

void startCameraServer();
void setupLedFlash();
WebServer diagServer(80);
String cameraDiagMsg = "OK";
bool cameraReady = false;

static String probeI2CSensors() {
  String report = "I2C scan on SDA=26, SCL=27: ";
  // Drive XCLK at 10 MHz on GPIO0 so camera sensor responds to I2C
  ledcAttach(XCLK_GPIO_NUM, 10000000, 1);
  ledcWrite(XCLK_GPIO_NUM, 1);
  pinMode(PWDN_GPIO_NUM, OUTPUT);
  digitalWrite(PWDN_GPIO_NUM, LOW);
  delay(50);

  Wire.begin(SIOD_GPIO_NUM, SIOC_GPIO_NUM);
  bool anyFound = false;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      anyFound = true;
      report += "0x" + String(addr, HEX) + " ";
      // Read 16-bit PID (0x300A/0x300B for OV3660/OV5640) and 8-bit PID (0x0A/0x0B for OV2640)
      Wire.beginTransmission(addr);
      Wire.write(0x30);
      Wire.write(0x0A);
      if (Wire.endTransmission() == 0 && Wire.requestFrom((int)addr, 2) == 2) {
        uint8_t hi = Wire.read();
        uint8_t lo = Wire.read();
        report += "(16bit_id=0x" + String((hi << 8) | lo, HEX) + ") ";
      }
      Wire.beginTransmission(addr);
      Wire.write(0x0A);
      if (Wire.endTransmission() == 0 && Wire.requestFrom((int)addr, 2) == 2) {
        uint8_t hi = Wire.read();
        uint8_t lo = Wire.read();
        report += "(8bit_id=0x" + String((hi << 8) | lo, HEX) + ") ";
      }
    }
  }
  if (!anyFound) {
    report += "none (check ribbon cable or 3.3V sensor power)";
  }
  Wire.end();
  ledcDetach(XCLK_GPIO_NUM);
  return report;
}

void setup() {
  Serial.begin(115200);
  Serial.setDebugOutput(true);
  Serial.println();

  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.frame_size = FRAMESIZE_UXGA;
  config.pixel_format = PIXFORMAT_JPEG;  // for streaming
  //config.pixel_format = PIXFORMAT_RGB565; // for face detection/recognition
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.jpeg_quality = 12;
  config.fb_count = 1;
  config.jpeg_buffer_size = 0;

  // if PSRAM IC present, init with UXGA resolution and higher JPEG quality
  //                      for larger pre-allocated frame buffer.
  if (config.pixel_format == PIXFORMAT_JPEG) {
    if (psramFound()) {
      config.jpeg_quality = 10;
      config.fb_count = 2;
      config.grab_mode = CAMERA_GRAB_LATEST;
    } else {
      // Limit the frame size when PSRAM is not available
      config.frame_size = FRAMESIZE_SVGA;
      config.fb_location = CAMERA_FB_IN_DRAM;
    }
  } else {
    // Best option for face detection/recognition
    config.frame_size = FRAMESIZE_240X240;
#if CONFIG_IDF_TARGET_ESP32S3
    config.fb_count = 2;
#endif
  }

#if defined(CAMERA_MODEL_ESP_EYE)
  pinMode(13, INPUT_PULLUP);
  pinMode(14, INPUT_PULLUP);
#endif

  // Try multiple XCLK frequencies (some OV3660/clone sensors fail probe at 20MHz)
  const int xclkFreqs[] = {20000000, 10000000, 8000000, 16000000};
  esp_err_t err = ESP_FAIL;
  for (int i = 0; i < 4; i++) {
    pinMode(PWDN_GPIO_NUM, OUTPUT);
    digitalWrite(PWDN_GPIO_NUM, HIGH);
    delay(80);
    digitalWrite(PWDN_GPIO_NUM, LOW);
    delay(80);

    config.xclk_freq_hz = xclkFreqs[i];
    Serial.printf("Trying esp_camera_init at XCLK=%d Hz...\n", config.xclk_freq_hz);
    err = esp_camera_init(&config);
    if (err == ESP_OK) {
      Serial.printf("Camera init OK at XCLK=%d Hz\n", config.xclk_freq_hz);
      break;
    }
    Serial.printf("Camera init failed at %d Hz with error 0x%x\n", config.xclk_freq_hz, err);
    esp_camera_deinit();
    delay(100);
  }

  if (err == ESP_OK) {
    cameraReady = true;
    sensor_t *s = esp_camera_sensor_get();
    // initial sensors are flipped vertically and colors are a bit saturated
    if (s->id.PID == OV3660_PID) {
      s->set_vflip(s, 1);        // flip it back
      s->set_brightness(s, 1);   // up the brightness just a bit
      s->set_saturation(s, -2);  // lower the saturation
    }
    // Drop down frame size for smooth streaming while keeping enough detail for face recognition
    if (config.pixel_format == PIXFORMAT_JPEG) {
      s->set_framesize(s, FRAMESIZE_VGA);
    }

#if defined(CAMERA_MODEL_M5STACK_WIDE) || defined(CAMERA_MODEL_M5STACK_ESP32CAM)
    s->set_vflip(s, 1);
    s->set_hmirror(s, 1);
#endif

#if defined(CAMERA_MODEL_ESP32S3_EYE)
    s->set_vflip(s, 1);
#endif

// Setup LED FLash if LED pin is defined in camera_pins.h
#if defined(LED_GPIO_NUM)
    setupLedFlash();
#endif
  } else {
    cameraReady = false;
    cameraDiagMsg = "Camera init failed (0x" + String(err, HEX) + "). " + probeI2CSensors();
    Serial.println(cameraDiagMsg);
  }

  bool wifiConnected = false;
  if (strcmp(ssid, "**********") != 0 && strlen(ssid) > 0) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, password);
    WiFi.setSleep(false);

    Serial.print("WiFi connecting");
    unsigned long startMs = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - startMs < 15000) {
      delay(500);
      Serial.print(".");
    }
    Serial.println("");
    wifiConnected = (WiFi.status() == WL_CONNECTED);
  }

  if (wifiConnected) {
    Serial.println("WiFi connected");
    if (cameraReady) {
      startCameraServer();
    } else {
      diagServer.on("/", []() { diagServer.send(200, "text/plain", cameraDiagMsg); });
      diagServer.begin();
    }
    Serial.print("Ready! Use 'http://");
    Serial.print(WiFi.localIP());
    Serial.println("' (stream at :81/stream)");
  } else {
    Serial.println("Starting fallback WiFi Hotspot: ESP32-CAM-Attendance (pass: 12345678)");
    WiFi.mode(WIFI_AP);
    WiFi.softAP("ESP32-CAM-Attendance", "12345678");
    if (cameraReady) {
      startCameraServer();
    } else {
      diagServer.on("/", []() { diagServer.send(200, "text/plain", cameraDiagMsg); });
      diagServer.begin();
    }
    Serial.print("Ready! Connect to WiFi 'ESP32-CAM-Attendance' and open 'http://");
    Serial.print(WiFi.softAPIP());
    Serial.println("' (stream at :81/stream)");
  }
}

void loop() {
  if (!cameraReady) {
    diagServer.handleClient();
    delay(10);
  } else {
    delay(10000);
  }
}
