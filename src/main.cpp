#include <Arduino.h> 
#include <esp_now.h>
#include <WiFi.h>
#include <ModbusMaster.h>

// ================= RS485 PINS (T-SimHat P2) =================
#define RS485_RX   18
#define RS485_TX   19
#define RS485_DIR  23   // DE/RE control pin

HardwareSerial RS485Serial(1);
ModbusMaster soil;

// ================= TARGET MAC ADDRESSES =================
uint8_t mac_LILYGO2[] = {0x68,0xFE,0x71,0x03,0x38,0x1C};
uint8_t mac_LILYGO3[] = {0xC8,0x2E,0x18,0xAC,0x52,0x34};
uint8_t mac_HELTEC1[] = {0x24,0x58,0x7C,0x5B,0x3C,0xA8};
uint8_t mac_HELTEC2[] = {0x00,0x00,0x00,0x00,0x00,0x00}; // <-- CHANGE THIS TO YOUR HELTEC 2 MAC!

// ================= EXPANDED DATA STRUCTURE =================
typedef struct {
  int node_id;
  float moisture;      
  float temperature;   
  float conductivity;  
  float ph;            
} SensorData;

SensorData data;

// ================= RS485 DIRECTION CONTROL =================
void preTransmission() {
  digitalWrite(RS485_DIR, HIGH);  // Switch module to TX Mode (Sending Request)
}

void postTransmission() {
  digitalWrite(RS485_DIR, LOW);   // Switch module back to RX Mode (Listening for reply)
}

// ================= ESP-NOW CALLBACKS =================
void OnDataRecv(const uint8_t *mac_addr, const uint8_t *incomingData, int len) {
  (void)mac_addr;
  SensorData incoming;
  memcpy(&incoming, incomingData, sizeof(incoming));
  Serial.print("Received from Node: ");
  Serial.println(incoming.node_id);
}

void addPeer(uint8_t *peer_addr){
  esp_now_peer_info_t peerInfo = {};
  memcpy(peerInfo.peer_addr, peer_addr, 6);
  peerInfo.channel = 0;
  peerInfo.encrypt = false;

  if (esp_now_add_peer(&peerInfo) != ESP_OK) {
    Serial.println("Failed to add peer");
  }
}

// ================= SETUP =================
void setup() {
  Serial.begin(115200);

  // 1. Initialize RS485 Flow Control Hardware
  pinMode(RS485_DIR, OUTPUT);
  digitalWrite(RS485_DIR, LOW);

  // 2. Start RS485 UART at 4800 Baud rate
  RS485Serial.begin(4800, SERIAL_8N1, RS485_RX, RS485_TX);

  // 3. Configure Modbus Library callbacks
  soil.begin(1, RS485Serial);
  soil.preTransmission(preTransmission);
  soil.postTransmission(postTransmission);
  Serial.println("Soil Sensor Configured.");

  // 4. Initialize Wi-Fi Communication for ESP-NOW
  WiFi.mode(WIFI_STA);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init failed");
    return;
  }

  // 5. Register ESP-NOW callbacks and link target nodes
  esp_now_register_recv_cb(OnDataRecv);

  addPeer(mac_LILYGO2);
  addPeer(mac_LILYGO3);
  addPeer(mac_HELTEC1);
  addPeer(mac_HELTEC2);

  // Identify this specific transmitter unit
  data.node_id = 1; 
  Serial.println("System Ready. Beginning collection loop...\n");
}

// ================= LOOP =================
void loop() {
  // Clear out any residual tracking characters sitting in the serial buffer
  while(RS485Serial.available() > 0) {
    RS485Serial.read();
  }

  Serial.println("Polling Soil Sensor registers...");
  uint8_t result = soil.readHoldingRegisters(0x0000, 4);

  if (result == soil.ku8MBSuccess) {
    // Collect the raw whole-integers out of the Modbus buffer
    uint16_t moisture = soil.getResponseBuffer(0);
    uint16_t temp     = soil.getResponseBuffer(1);
    uint16_t ec       = soil.getResponseBuffer(2);
    uint16_t ph       = soil.getResponseBuffer(3);

    // Apply scaling divisions to match native scientific floating units
    data.moisture    = moisture / 10.0;
    data.temperature = temp / 10.0;
    data.conductivity = ec; 
    data.ph          = ph / 10.0;

    // Local Verification Printing
    Serial.println("========== LOCAL SOIL DATA ==========");
    Serial.printf("  Moisture: %.1f %%\n", data.moisture);
    Serial.printf("  Temp    : %.1f °C\n", data.temperature);
    Serial.printf("  EC      : %.0f us/cm\n", data.conductivity);
    Serial.printf("  pH      : %.1f\n", data.ph);
    Serial.println("=====================================");
  } 
  else {
    Serial.print("[WARNING] Modbus Error: 0x");
    Serial.println(result, HEX);
    
    // Clear structure safely if the connection cuts out so we don't broadcast old data
    data.moisture = 0.0;
    data.temperature = 0.0;
    data.conductivity = 0.0;
    data.ph = 0.0;
  }

  // 6. Transmit the structure pack over the radio to all receivers
  Serial.println("Broadcasting packet via ESP-NOW...");
  esp_now_send(mac_LILYGO2, (uint8_t *)&data, sizeof(data));
  esp_now_send(mac_LILYGO3, (uint8_t *)&data, sizeof(data));
  esp_now_send(mac_HELTEC1, (uint8_t *)&data, sizeof(data));
  esp_now_send(mac_HELTEC2, (uint8_t *)&data, sizeof(data));

  Serial.println("Transmission burst complete.\n");

  // Keep a clean 4-second delay window so the radio doesn't jam the 4800 baud serial lane
  delay(4000); 
}