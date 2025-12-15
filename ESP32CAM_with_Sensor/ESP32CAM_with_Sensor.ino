/*
 * ESP32-CAM with RD-03E Sensor
 * - Provides camera frames via HTTP on request
 * - Reads distance sensor data via UART0 (GPIO3 RX, GPIO1 TX)
 * - Broadcasts sensor data + ESP32-CAM IP via UDP every 2 seconds when not receiving capture requests
 * 
 * Pin Connections (based on ESP32-CAM pinout):
 * - RD-03E RX -> ESP32-CAM GPIO1 (U0_TXD)
 * - RD-03E TX -> ESP32-CAM GPIO3 (U0_RXD)
 * - RD-03E VCC -> 5V
 * - RD-03E GND -> GND
 * 
 * Endpoints:
 * - GET / or GET /capture - Single camera frame
 */

#include "esp_camera.h"
#include <WiFi.h>
#include <WiFiUdp.h>

// ===== WiFi Configuration =====
const char* ssid = "FIFI";        // Replace with your WiFi network name
const char* password = "12345678"; // Replace with your WiFi password

// ===== UDP Configuration =====
WiFiUDP udp;
WiFiUDP udpLog;  // Separate UDP instance for logging
IPAddress broadcastIP(255, 255, 255, 255);  // Broadcast to all devices on network
const int udpPort = 12345;
const int udpLogPort = 13131;  // Port for serial log broadcasting
unsigned long lastCaptureRequestTime = 0;
unsigned long lastUdpSendTime = 0;
const unsigned long captureTimeout = 5000;  // 5 seconds - if no capture request, start broadcasting
const unsigned long udpSendInterval = 2000; // 2 seconds - broadcast interval
bool wifiConnected = false;  // Track WiFi connection status for logging

// ===== Camera Configuration (AI-Thinker ESP32-CAM) =====
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

// ===== RD-03E Sensor Configuration =====
// Using UART0 (Serial) - GPIO3 (RX), GPIO1 (TX)
// Note: This shares with USB serial, but ESP32-CAM doesn't have USB
uint8_t RX_BUF[64] = {0};  
uint8_t RX_count = 0;      
uint8_t RX_temp;           
uint16_t range;
float currentDistance = 0.0; // Track current distance in meters
uint8_t currentGesture = 0x00; // Track current gesture
bool sensorDataValid = false; // Flag to indicate if we have valid sensor data

// ===== HTTP Server =====
WiFiServer server(80);

// ===== Custom Logging Functions =====
// These functions send logs ONLY via UDP to avoid interfering with sensor data on Serial
void logPrint(const char* message) {
  if (wifiConnected) {
    udpLog.beginPacket(broadcastIP, udpLogPort);
    udpLog.write((uint8_t*)message, strlen(message));
    udpLog.endPacket();
  }
}

void logPrintln(const char* message) {
  if (wifiConnected) {
    char buffer[512];
    snprintf(buffer, sizeof(buffer), "%s\n", message);
    udpLog.beginPacket(broadcastIP, udpLogPort);
    udpLog.write((uint8_t*)buffer, strlen(buffer));
    udpLog.endPacket();
  }
}

void logPrintf(const char* format, ...) {
  if (wifiConnected) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    
    udpLog.beginPacket(broadcastIP, udpLogPort);
    udpLog.write((uint8_t*)buffer, strlen(buffer));
    udpLog.endPacket();
  }
}

void setup() {
  // Initialize Serial for RD-03E sensor at 256000 baud
  // Using UART0 (GPIO3 RX, GPIO1 TX)
  // Note: Debug output disabled to prevent interference with sensor data
  // All logs will be sent via UDP after WiFi connects
  Serial.begin(256000);
  //Serial.println("starting serial");
  delay(1000);

  // Initialize camera (no logging to avoid Serial interference)
  if (!initCamera()) {
    delay(5000);
    ESP.restart();
  }

  // Connect to WiFi
  connectToWiFi();
    //Serial.println("connecting to ifi");

  // Start HTTP server for camera frames
  server.begin();
  logPrintln("HTTP server started");
  logPrint("Camera URL: http://");
  logPrint(WiFi.localIP().toString().c_str());
  logPrintln("/");
  logPrintln("RD-03E sensor initialized on UART0 (GPIO3 RX, GPIO1 TX)");
  logPrintln("========================================\n");
}

void loop() {
  /*
if (WiFi.status() != WL_CONNECTED) {
     logPrintln("wifi not connected,connecting");
        connectToWiFi();
    }   
    */
  // Read sensor data from UART0
  readSensorData();
  
  // Handle HTTP requests for camera frames
  handleCameraRequests();
  
  // Send UDP broadcast every 2 seconds
  // - Active mode (receiving captures): send only sensor data
  // - Idle mode (no captures for 5s): send sensor data + IP
  if (millis() - lastUdpSendTime >= udpSendInterval) {
    unsigned long timeSinceLastCapture = millis() - lastCaptureRequestTime;
    bool isIdle = (timeSinceLastCapture >= captureTimeout);
    sendDataViaUDP(isIdle);
    lastUdpSendTime = millis();
  }
}

// ===== Camera Initialization =====
bool initCamera() {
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
  config.pin_sscb_sda = SIOD_GPIO_NUM;
  config.pin_sscb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_JPEG;

  // Init with high specs for quality
  if (psramFound()) {
    config.frame_size = FRAMESIZE_UXGA;  // 1600x1200
    config.jpeg_quality = 10;             // 0-63 lower means higher quality
    config.fb_count = 2;
  } else {
    config.frame_size = FRAMESIZE_SVGA;   // 800x600
    config.jpeg_quality = 12;
    config.fb_count = 1;
  }

  // Camera init
  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    return false;
  }

  // Adjust sensor settings
  sensor_t * s = esp_camera_sensor_get();
  if (s != NULL) {
    s->set_framesize(s, FRAMESIZE_VGA); // 640x480 for better performance
  }

  return true;
}

// ===== WiFi Connection =====
void connectToWiFi() {
      //Serial.println("Start connect to wifi");
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid, password);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    attempts++;
  }

  if (WiFi.status() == WL_CONNECTED) {
        //Serial.println("Wifi connected");
    wifiConnected = true;  // Enable UDP logging
    delay(100); // Small delay to ensure WiFi is stable
    logPrintln("\nWiFi connected!");
    logPrint("IP Address: ");
    logPrintln(WiFi.localIP().toString().c_str());
    logPrint("Broadcasting UDP to: ");
    logPrint(broadcastIP.toString().c_str());
    logPrint(":");
    logPrintf("%d\n", udpPort);
    logPrint("Logging UDP to port: ");
    logPrintf("%d\n", udpLogPort);
  } else {
    ESP.restart();
  }
     // Serial.println("end copnnect to wifi");
}

// ===== Read RD-03E Sensor Data =====
void readSensorData() {
  // Check for data from Serial (UART0)
  while (Serial.available()) {
    RX_temp = Serial.read(); // Read a byte from Serial
    RX_BUF[RX_count++] = RX_temp; // Store it in the buffer

    // Check if we have a valid packet (minimum 5 bytes needed)
    if (RX_count >= 5) {
      // Check for valid frame: AA + distance (2 bytes) + gesture (1 byte) + 55
      if (RX_BUF[0] == 0xAA && RX_BUF[RX_count - 1] == 0x55) {
        // Extract distance and gesture
        range = (RX_BUF[2] << 8) | RX_BUF[1]; // Combine distance bytes in little-endian format
        currentGesture = RX_BUF[3]; // Gesture information (1 byte)

        // Convert distance to meters
        currentDistance = range / 100.0; // Convert cm to meters
        sensorDataValid = true;

        // Output distance in meters and gesture for debugging
        logPrintf("[SENSOR] Distance: %.2f m, Gesture: 0x%02X\n", currentDistance, currentGesture);

        // Reset buffer and count after processing a packet
        memset(RX_BUF, 0x00, sizeof(RX_BUF));
        RX_count = 0;
      } else {
        // If we receive an unexpected byte, reset the buffer if full
        if (RX_count >= sizeof(RX_BUF)) {
          memset(RX_BUF, 0x00, sizeof(RX_BUF));
          RX_count = 0;
        }
      }
    }
  }
}

// ===== Handle Camera HTTP Requests =====
void handleCameraRequests() {
  WiFiClient client = server.available();
  
  if (client) {
    String currentLine = "";
    String request = "";
    
    while (client.connected()) {
      if (client.available()) {
        char c = client.read();
        request += c;
        
        if (c == '\n') {
          if (currentLine.length() == 0) {
            // Parse request
            if (request.indexOf("GET / ") >= 0 || request.indexOf("GET /capture") >= 0) {
              // Capture and send single frame
              lastCaptureRequestTime = millis(); // Update last capture time
              sendCameraFrame(client);
            } else {
              // 404 Not Found
              client.println("HTTP/1.1 404 Not Found");
              client.println("Content-Type: text/html");
              client.println("Connection: close");
              client.println();
              client.println("<!DOCTYPE HTML><html><body><h1>404 Not Found</h1></body></html>");
            }
            break;
          } else {
            currentLine = "";
          }
        } else if (c != '\r') {
          currentLine += c;
        }
      }
    }
    
    delay(1);
    client.stop();
  }
}

// ===== Send Single Camera Frame =====
void sendCameraFrame(WiFiClient &client) {
  camera_fb_t * fb = esp_camera_fb_get();
  
  if (!fb) {
    client.println("HTTP/1.1 500 Internal Server Error");
    client.println("Content-Type: text/plain");
    client.println("Connection: close");
    client.println();
    client.println("Camera capture failed");
    return;
  }

  client.println("HTTP/1.1 200 OK");
  client.println("Content-Type: image/jpeg");
  client.println("Content-Disposition: inline; filename=capture.jpg");
  client.printf("Content-Length: %d\r\n", fb->len);
  client.println("Connection: close");
  client.println();
  
  client.write(fb->buf, fb->len);
  
  esp_camera_fb_return(fb);
}

// ===== Send Sensor Data via UDP =====
// isIdle: true = send IP + sensor data, false = send only sensor data
void sendDataViaUDP(bool isIdle) {
  if (WiFi.status() != WL_CONNECTED) {
    logPrintln("[UDP] WiFi not connected!");
    return;
  }
  
  char udpBuffer[256];
  
  if (isIdle) {
    // Idle mode: send IP + sensor data
    if (sensorDataValid) {
      snprintf(udpBuffer, sizeof(udpBuffer),
               "{\"ip\":\"%s\",\"distance\":%.2f}",
               WiFi.localIP().toString().c_str(),
               currentDistance);
    } else {
      snprintf(udpBuffer, sizeof(udpBuffer),
               "{\"ip\":\"%s\",\"distance\":null}",
               WiFi.localIP().toString().c_str());
    }
    logPrintf("[UDP-IDLE] Sent: %s\n", udpBuffer);
  } else {
    // Active mode: send only sensor data
    if (sensorDataValid) {
      snprintf(udpBuffer, sizeof(udpBuffer),
               "{\"distance\":%.2f}",
               currentDistance);
    } else {
      snprintf(udpBuffer, sizeof(udpBuffer),
               "{\"distance\":null}");
    }
    logPrintf("[UDP-ACTIVE] Sent: %s\n", udpBuffer);
  }
  
  udp.beginPacket(broadcastIP, udpPort);
  udp.write((uint8_t*)udpBuffer, strlen(udpBuffer));
  int result = udp.endPacket();
  
  if (result != 1) {
    logPrintf("[UDP] Send failed (code: %d)\n", result);
  }
}
