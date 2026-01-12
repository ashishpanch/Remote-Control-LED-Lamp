
// https://github.com/sparkfun/SparkFun_ICM-20948_ArduinoLibrary
#include "ICM_20948.h"


// Various libraries included as part of the ESP32 Arduino Core
// https://github.com/pioarduino/platform-espressif32
#include "esp_sleep.h"
#include "driver/rtc_io.h"
#include <esp_bt.h>
#include <BLEClient.h>
#include "BLEDevice.h"

#include "color.h"

/*
* Base bluetooth code sourced from completed code from Lab 3 Part 3.
*/

#define BUTTON_PIN_BITMASK(GPIO) (1ULL << GPIO)
#define WAKEUP_GPIO GPIO_NUM_6

// The remote service we wish to connect to.
static BLEUUID serviceUUID("91c8a2ba-5eb1-445c-91c3-9f2ca65ea66a");
// The characteristic of the remote service we are interested in.
static BLEUUID charUUID("4fed534d-274f-4934-acd1-6dd44ccc4df3");

// Connection control booleans
static boolean doConnect = false;
static boolean connected = false;
static boolean doScan = false;

// Pointers to Bluetooth objects
static BLERemoteCharacteristic *pRemoteCharacteristic;
static BLEAdvertisedDevice *myDevice;
static BLEClient *pClient = nullptr;

// Default lamp color (off)
uint32_t lampColor = 0x000000;

ICM_20948_I2C myICM;

// FIR averaging filter for accelerometer
#define FIR_TAPS 8
static float firBufX[FIR_TAPS];
static float firBufY[FIR_TAPS];
static uint8_t firIdx = 0;
static bool firInit = false;
static const float invFIRTaps = 1.0f / (float)FIR_TAPS;

// Callback functions
static void notifyCallback(BLERemoteCharacteristic *pBLERemoteCharacteristic, uint8_t *pData, size_t length, bool isNotify) {
  Serial.print("Notify callback for characteristic ");
  Serial.print(pBLERemoteCharacteristic->getUUID().toString().c_str());
  Serial.print(" of data length ");
  Serial.println(length);
  Serial.print("data: ");
  Serial.write(pData, length);
  Serial.println();
}

class MyClientCallback : public BLEClientCallbacks {
  void onConnect(BLEClient *pclient) {}

  void onDisconnect(BLEClient *pclient) {
    connected = false;
    Serial.println("onDisconnect");
  }
};

bool connectToServer() {
  Serial.print("Forming a connection to ");
  Serial.println(myDevice->getAddress().toString().c_str());

  // Part 3 TODO #2: Create a client using the BLEDevice API we used to create the server
  pClient = BLEDevice::createClient();
  Serial.println("Client successfully created!");

  pClient->setClientCallbacks(new MyClientCallback());

  // Connect to the remote BLE Server.
  pClient->connect(myDevice);  // if you pass BLEAdvertisedDevice instead of address, it will be recognized type of peer device address (public or private)
  Serial.println(" - Connected to server");
  pClient->setMTU(517);  //set client to request maximum MTU from server (default is 23 otherwise)

  // Part 3 TODO #3: Obtain a reference to the service we are after in the remote BLE server.
  // What should we pass in to getService so that we can recognize our desired BLE Service
  BLERemoteService *pRemoteService = pClient->getService(serviceUUID);
  if (pRemoteService == nullptr) {
    Serial.print("Failed to find our service UUID: ");
    Serial.println(serviceUUID.toString().c_str());
    pClient->disconnect();
    return false;
  }
  Serial.println(" - Found our service");

  // Part 3 TODO #4: Obtain a reference to the characteristic in the service of the remote BLE server.
  // In the same way that we found our service, but use that Service to get our desired Characteristic
  pRemoteCharacteristic = pRemoteService->getCharacteristic(charUUID);
  if (pRemoteCharacteristic == nullptr) {
    Serial.print("Failed to find our characteristic UUID: ");
    Serial.println(charUUID.toString().c_str());
    pClient->disconnect();
    return false;
  }
  Serial.println(" - Found our characteristic");

  if (pRemoteCharacteristic->canRead()) {
    String value = pRemoteCharacteristic->readValue();
    Serial.print("The characteristic value was: ");
    Serial.println(value.c_str());
  }

  connected = true;
  return true;
}
/**
 * Scan for BLE servers and find the first one that advertises the service we are looking for.
 */
class MyAdvertisedDeviceCallbacks : public BLEAdvertisedDeviceCallbacks {
  /**
   * Called for each advertising BLE server.
   */
  void onResult(BLEAdvertisedDevice advertisedDevice) {
    Serial.print("BLE Advertised Device found: ");
    Serial.println(advertisedDevice.toString().c_str());

    // We have found a device, let us now see if it contains the service we are looking for.
    if (advertisedDevice.haveServiceUUID() && advertisedDevice.isAdvertisingService(serviceUUID)) {

      BLEDevice::getScan()->stop();
      myDevice = new BLEAdvertisedDevice(advertisedDevice);
      doConnect = true;
      doScan = true;

    }  // Found our server
  }  // onResult
};  // MyAdvertisedDeviceCallbacks

void setup() {
    Serial.begin(115200);
    delay(1000);

    // reset vars after sleep just in case
    connected = false;
    doConnect = false;
    doScan = false;
    pRemoteCharacteristic = nullptr;
    myDevice = nullptr;
    pClient = nullptr;

    // startup variable to enter loop at least once on startup
    bool startup = true;

    // deinitialize rtc gpio to reuse button as normal GPIO
    rtc_gpio_deinit(WAKEUP_GPIO);

    // setup GPIO/button for use in wake
    gpio_config_t io_conf;
    io_conf.pin_bit_mask = (1ULL << WAKEUP_GPIO); // Bit mask for the pin
    io_conf.mode = GPIO_MODE_INPUT;               // Set as input mode
    io_conf.pull_up_en = GPIO_PULLUP_ENABLE;      // Enable internal pull-up resistor
    io_conf.pull_down_en = GPIO_PULLDOWN_DISABLE; // Disable internal pull-down resistor
    io_conf.intr_type = GPIO_INTR_DISABLE;        // Disable interrupts
    
    // Apply the configuration
    gpio_config(&io_conf);

    // Setup I2C and IMU
    Wire.begin(19, 20);
    Wire.setClock(400000);
    myICM.begin(Wire, true);

    Serial.println("Starting Arduino BLE Client application...");
    BLEDevice::init("lampRemote");

    // Start a blocking scan for new devices
    BLEScan *pBLEScan = BLEDevice::getScan();
    pBLEScan->setAdvertisedDeviceCallbacks(new MyAdvertisedDeviceCallbacks());
    pBLEScan->setInterval(1349);
    pBLEScan->setWindow(449);
    pBLEScan->setActiveScan(true);
    pBLEScan->start(5, false);

    Serial.println("Scanning for BLE servers...");

    // if button pressed, continue scanning and sending rgb values
    while(startup || gpio_get_level(WAKEUP_GPIO) == 0) {
      startup = false; // loop only once on startup
      if (doConnect == true) {
        if (connectToServer()) {
          Serial.println("We are now connected to the BLE Server.");
        } else {
          Serial.println("We have failed to connect to the server; there is nothing more we will do.");
        }
        doConnect = false;
      }
      
      if (connected) {

        // Send 32 bit integer encoded with RGB value to the lamp
        pRemoteCharacteristic->writeValue((uint8_t*)&lampColor, sizeof(uint32_t));    

      }


        // get all readings from the IMU
        myICM.getAGMT();
        float rawAccX = myICM.accX();
        float rawAccY = myICM.accY();

        // Initialize FIR buffer on first sample
        if (!firInit) {
          for (int i = 0; i < FIR_TAPS; ++i) {
            firBufX[i] = rawAccX;
            firBufY[i] = rawAccY;
          }
          firInit = true;
          firIdx = 0;
        }

        // Insert newest sample into circular buffer
        firBufX[firIdx] = rawAccX;
        firBufY[firIdx] = rawAccY;
        firIdx = (firIdx + 1) % FIR_TAPS;

        // Compute FIR
        float sumX = 0.0f;
        float sumY = 0.0f;
        for (int i = 0; i < FIR_TAPS; ++i) {
          sumX += firBufX[i];
          sumY += firBufY[i];
        }
        float filtAccX = sumX * invFIRTaps;
        float filtAccY = sumY * invFIRTaps;

        // Use filtered values for color mapping
        lampColor = imuToColor(filtAccX, filtAccY, 200, 1000);

        // Serial.printf("Raw X: %.2f Raw Y: %.2f | Filt X: %.2f Filt Y: %.2f\n\n", rawAccX, rawAccY, filtAccX, filtAccY);

      delay(50);
    }

    rgbLedWrite(8, 0,0,0);

    // sleep IMU
    myICM.sleep();

    // stop scanning if still active and remove callback
    pBLEScan->stop();
    pBLEScan->setAdvertisedDeviceCallbacks(nullptr);

    // deallocate and deinit memory and peripherals
    if (pClient) {
      if (pRemoteCharacteristic) {
        pRemoteCharacteristic = nullptr;
      }

      if (pClient->isConnected()) {
        Serial.println("Disconnecting client...");
        pClient->disconnect();
      }
      pClient = nullptr;
    }

    if (myDevice) {
      delete myDevice;
      myDevice = nullptr;
    }

    delay(150);

    // disable bluetooth controller
    // deinit function causes memory errors
    esp_bt_controller_disable();
    // esp_bt_controller_deinit();
    // BLEDevice::deinit(false);
    // esp_bluedroid_disable();
    // esp_bluedroid_deinit();

    delay(150);

    // initialize rtc gpio for wakeup
    rtc_gpio_init(WAKEUP_GPIO);
    rtc_gpio_pullup_en(WAKEUP_GPIO);
    rtc_gpio_pulldown_dis(WAKEUP_GPIO);

    esp_sleep_enable_ext1_wakeup(BUTTON_PIN_BITMASK(WAKEUP_GPIO), ESP_EXT1_WAKEUP_ANY_LOW);  //1 = High, 0 = Low

    // go to sleep until button pressed again
    Serial.println("Entering deep sleep");
    Serial.flush();
    esp_deep_sleep_start();

    
}

void loop() {

}