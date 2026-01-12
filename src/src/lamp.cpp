// arduino library
#include <Arduino.h>

// Library used in Lab 4 Part 4 For NVS Key Value Storage
// https://github.com/espressif/arduino-esp32/tree/master/libraries/Preferences
#include <Preferences.h>

// Library to program NeoPixel LED Strip
// https://github.com/adafruit/Adafruit_NeoPixel
#include <Adafruit_NeoPixel.h>

//Library used in Lab 2
// https://github.com/adafruit/Adafruit_MPR121
#include <Adafruit_MPR121.h>

// ESP32 I2C driver that comes with the core
// https://github.com/espressif/arduino-esp32/tree/master/libraries/Wire
#include <Wire.h>

// ESP32 BLE library for Server Side
// https://github.com/espressif/arduino-esp32/tree/master/libraries/BLE
#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEServer.h>
#include <BLE2902.h>

// ESP32Time Real Time Clock used to serve as Onboard Time
// https://github.com/fbiego/ESP32Time
#include <ESP32Time.h>
#include "Goldelox_Serial_4DLib.h"
#include "Goldelox_Const4D.h"

//In this code I referenced a few previous lab sections to help setup peripherals, NVS, and BLE
// Lab 3 Part 2: BLE server setup
// Lab 2 Part 6: MPR121 keypad
// Lab 2 Part 4: uLCD (Goldelox) display setup
// Lab 4 Part 4: NVS read/write pattern

//Pin and NeoPixel Setup for LED Strip
constexpr uint8_t  LED_PIN = 10;
constexpr uint16_t NUM_LEDS = 255;

// Hardware Serial and Object Setup for ULCD Screen
HardwareSerial hwSerial(1);
Goldelox_Serial_4DLib Display(&hwSerial);
#define LCD_RESET_PIN 5 //Reset Pin (Required for screen to refresh originally and print screen) (learned this the hardway in Lab 3)

ESP32Time rtc(0); //RTC Clock with 0 Offset 

//NeoPixel Set up and Keypad Intitialization
Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);
Adafruit_MPR121 cap = Adafruit_MPR121();


// This structure maintains the full lamp status (base code used for NVS from Lab 4 Part 4)
// It keeps track of the current power status, the r g and b values, the mode, the animation frame, and the specific mode
// There are 4 Modes the the lamp switches between: 0 is remote contro1; 1 is Static Mode; 2 is Dynamic Mode; 3 is Time Setup
// Priority for the modes goes as follows: Whenever bluetooth server recieves a message mode switches to Remote Control from the Current Mode (excpet for time setup which takes priority over all)
struct LampState {
  bool    power = true;
  uint8_t r     = 255;
  uint8_t g     = 255;
  uint8_t b     = 255;
  uint8_t mode  = 0; //There are 4 Modes: 0 is remote contro1; 1 is Static Mode; 2 is Animation Mode; 3 is Time Setup
  uint8_t staticIndex = 0;
  uint8_t dynamicIndex= 0;
  uint32_t animation_Frame = 0;
};

static LampState state;
static Preferences prefs; //NVS Handle

//Global varaibles set for debounce in animation and store the RTC values
static bool dirty = false;
static uint32_t lastChangeMs = 0;
static uint32_t lastAnimSaveMs = 0;
static uint32_t lastTimePrintMs = 0;
static uint32_t lastDisplayUpdateMs = 0;
static uint32_t lastRtcSaveMs = 0;

//Intervals to Save NVS for Animations and also Screen 
static const uint32_t SAVE_DELAY_MS = 150;
static const uint32_t ANIM_SAVE_INTERVAL_MS = 200;
static const uint32_t TIME_PRINT_INTERVAL_MS =1000;
static const uint32_t DISPLAY_INTERVAL_MS = 1000;

//Keeps track of the last mode
static uint8_t lastMode = 0;

// NVS Keys
static const char* NS = "lamp";
static const char* K_PWR = "pwr";
static const char* K_R = "r";
static const char* K_G = "g";
static const char* K_B = "b";
static const char* K_MD = "mode";
static const char* K_SI = "staticIndex";
static const char* K_DI = "dynamicIndex";
static const char* K_AF = "animation_Frame";
static const char* K_TIME = "rtc_time";

//Time Setup Screen UI Variables for the blinking cursor
int changedDigitIndex = -1;
int cursorRow = 0;
int cursorCol = 0;

//BLE UUID Setup for the lamp service and RGB characteristic
// Source Code adapted from Lab 3 Part 2: BLE Server Setup
static BLEUUID SERVICE_UUID("91c8a2ba-5eb1-445c-91c3-9f2ca65ea66a");
static BLEUUID RGB_CHAR_UUID("4fed534d-274f-4934-acd1-6dd44ccc4df3");
BLECharacteristic* pRgbChar = nullptr;

//Time SetUp Field
enum TimeSetupField { TS_MONTH, TS_DAY, TS_YEAR, TS_HOUR, TS_MINUTE, TS_DONE };

//Time setup flag
static bool inTimeSetup = false;
static TimeSetupField tsField = TS_MONTH;

//Time Setup Updating Values (Compares new values to old values and if invalid will revery to the original value)
static int tsMonth, tsDay, tsYear, tsHour, tsMinute;
static int origMonth, origDay, origYear, origHour, origMinute;

static String tsFieldBuffer;

// What happens after you press *
// Reverts back to Orginal Value and beginning of the field (UNDO button)
static unsigned long lastStarPressMs = 0;
static bool starPendingUndo = false;
static bool timeSetupInitialDrawDone = false;

// Track last values that were printed to uLCD
static int  lastHour  = -1, lastMinute = -1, lastSecond = -1;
static int  lastDay   = -1, lastMonth  = -1, lastYear   = -1;
static bool lastPower = true;
static uint8_t lastModeVal = 255, lastStatic = 255, lastDynamic = 255;
static bool mainInitialDrawDone = false;

//IF Mode is Static these serve as the color presets that can be cycled between
//Can add static colors here
const uint8_t STATIC_COUNT = 5;
uint8_t staticPresets[STATIC_COUNT][3] = {{255,170,100},{0,20,255},{255,0,180},{0,255,255},{255,80,0}};

//Static Color names to be displayed on the Screen
const char* staticNames[STATIC_COUNT] = {"Warm White","Blue","Magenta","Aqua","Orange"};

//Dynamic Animation Names that are used in the Display
const uint8_t DYNAMIC_COUNT = 5;
const char* dynamicNames[DYNAMIC_COUNT] = {"Comet","Campfire","Pulse","Rainfall","Color Cycle"};

//Arrays that store the names of the days of the Week and Month to use when printing Date to the ULCD Screen
const char* dayNames[] = {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
const char* monthNames[] = {"January","February","March","April","May","June","July","August","September","October","November","December"};

// To display ordinal suffix and the day of the week I used some resources:
// Stack Overflow example to calculate the ordinal suffix: https://stackoverflow.com/questions/21548099/function-for-getting-the-ordinal-of-a-number
// Day of the week uses ESP32Time's getDayofWeek() https://github.com/fbiego/ESP32Time
String getDaySuffix(int day) {
  if (day >= 11 && day <= 13) return "th";
  switch (day % 10) {
    case 1: return "st";
    case 2: return "nd";
    case 3: return "rd";
    default: return "th";
  }
}

//Indicates that the state has changed and should be updated to NVS
void markDirty() {
  dirty = true;
  lastChangeMs = millis();
}

//Sets LED Strip to 1 solid color (its used for static animation and also in remote control)
void solidColor(uint8_t r, uint8_t g, uint8_t b) {
  for (int i = 0; i < NUM_LEDS; i++)
    strip.setPixelColor(i, strip.Color(r, g, b));
  strip.show();
}

//Dynamic Animation for Comet: A head node that travels through the LED Strip with a color fading tail behind it.
//Uses a counter that counts frames and moves the head index and calculates the tail by finding its distance from the head.
void comet_animation() {
  state.animation_Frame++; //increment the frame counter
  uint16_t head = (state.animation_Frame * 1) % NUM_LEDS; //calculates the positon of the head node

  strip.clear();
  for (int i = 0; i < NUM_LEDS; i++) {
    int dist = (i >= head) ? (i - head) : (NUM_LEDS - (head - i)); //The distance from the comet head that is used to create the tail
    if (dist < 15) { //LED's less than a distance of 15 are illuminated
      uint8_t fade = 255 - dist * 12; //Calculates how faded out these lights are
      uint16_t hue = (state.animation_Frame * 6 + i * 120) % 65536; //Hue shifts with the frame number to cycle the colors
      uint32_t color = strip.ColorHSV(hue, 255, fade);
      strip.setPixelColor(i, color); //applies the color
    }
  }
  strip.show();
  delay(25);
  //Updates the LED Strip to show the current frame
}

//Dynamic Animation Campfire works by having a flashing orange and yellow flames that rise up the LED Strip upward to mimic a fire
//Establishes a 2D grid through counting the number of rows and how many leds in each row and the flames travel through the Strip in an updward fashon and cycle colors
void campfire_animation() {
  const int LED_PER_LAYER = 17;
  const int layers = NUM_LEDS / LED_PER_LAYER;
  const uint8_t flameCount = 18;

  //Act as the 2D Array to keep track of positoning
  static float flameLayer[flameCount];
  static int flameColumn[flameCount];

  //For the first frame create "fire sparks" at random positons
  if (state.animation_Frame == 0) {
    for (int i = 0; i < flameCount; i++) {
      flameLayer[i] = random(0, layers);
      flameColumn[i] = random(0, LED_PER_LAYER);
    }
  }
  //Fades away after intitial spark is created
  for (int i = 0; i < NUM_LEDS; i++) {
    uint32_t c = strip.getPixelColor(i);
    uint8_t r = (c >> 16) & 0xFF;
    uint8_t g = (c >> 8)  & 0xFF;
    uint8_t b =  c & 0xFF;

    //Reduce the rgb to create a trail like in comet
    strip.setPixelColor(i, strip.Color(r * 0.85, g * 0.70, b * 0.50));
  }

  for (int i = 0; i < flameCount; i++) {
    flameLayer[i] += 0.25 + sin(millis() * 0.002 + i) * 0.07;
    if (flameLayer[i] >= 0 && flameLayer[i] < layers) {
      int index = int(flameLayer[i]) * LED_PER_LAYER + flameColumn[i];

      //Determines the color of the flame based on where the flame is vertically
      float layerPos = flameLayer[i] / layers;
      uint8_t r, g, b;

      if (layerPos < 0.30) { //set to yellow 
        r = 255;
        g = 110 + random(0, 10);
        b = 10;
      }
      else if (layerPos < 0.80) { //set to dark orange
        int depth = layers - flameLayer[i];
        r = min(255, depth * 14);
        g = min(160, depth * 10);
        b = min(40,  depth * 2);
      }
      else {
        int depth = layers - flameLayer[i]; //red embers (less bright)
        r = min(255, depth * 11);
        g = min(90,  depth * 5);
        b = min(30,  depth * 1);
      }
      strip.setPixelColor(index, strip.Color(r, g, b));
    }
    //when spark reaches the top reset to the bottom
    if (flameLayer[i] >= layers) {
      flameLayer[i] = random(-3, 2);
      flameColumn[i] = random(0, LED_PER_LAYER);
    }
  }
  strip.show();
  state.animation_Frame++;
  delay(25);
}

//Dynamic Pulse Animation: LED slowly transitions like a breathing RGB Effect
// Uses a sine function with a frame counter to control the brightness across R G and B
void pulse_animation() {
  state.animation_Frame++;
  float t = (sin(state.animation_Frame * 0.05) + 1) * 0.5; //calculates the brightness by using a sin wave that is normalized to (0 and 1)
  uint8_t b = 50 + 205 * t;
  for (int i = 0; i < NUM_LEDS; i++)
    strip.setPixelColor(i, strip.Color(b, b/2, b));
  strip.show();
  delay(25);
}

//Dynamic rainfall animation works by having blue drops fall vertically downwaird to imitate rain
// Similiar to Campfire uses a 2D Base based off of the Layers and numbers of RGB and tracks positions of rain drops and restarts them when they reach the bottom
void rainfall_animation() {
  const int LED_PER_LAYER = 17;
  const int layers = NUM_LEDS / LED_PER_LAYER;
  const uint8_t dropCount = 10;

  //create a vertical later and horizontal column
  static float dropLayer[dropCount];
  static int dropColumn[dropCount];

  if (state.animation_Frame == 0) { //on the first frame create the droplet positions
    for (int i = 0; i < dropCount; i++) {
      dropLayer[i] = random(layers, layers + 15); //this is the visible range of the LED Strip
      dropColumn[i] = random(0, LED_PER_LAYER);
    }
  }
  for (int i = 0; i < NUM_LEDS; i++) { //fade the color for the previous pixel locations to induce the droplet trail
    uint32_t c = strip.getPixelColor(i);
    uint8_t r = (c >> 16) & 0xFF;
    uint8_t g = (c >> 8)  & 0xFF;
    uint8_t b = c & 0xFF;
    strip.setPixelColor(i, strip.Color(r * 0.7, g * 0.7, b * 0.7));
  }

  for (int i = 0; i < dropCount; i++) { //Update and draw every falling drop
    dropLayer[i] -= 0.25; //drop moves down every frame
    if (dropLayer[i] >= 0 && dropLayer[i] < layers) {
      int ledIndex = int(dropLayer[i]) * LED_PER_LAYER + dropColumn[i];
      strip.setPixelColor(ledIndex, strip.Color(0, 150, 255)); //original blue pixel color for the drop head
    }
    if (dropLayer[i] <= 0) { //when the droplet reaches the bottom restart it from the top
      dropLayer[i] = layers + random(5, 20);
      dropColumn[i] = random(0, LED_PER_LAYER);
    }
  }
  strip.show();
  state.animation_Frame++;
  delay(30);
}

//Dynamic Color Cycle animation cycles through the color hue smoothly.
//Uses a frame counter to go through a HSV hue value and convert it to RGB value to program to the LED Strip.
void color_cycle_animation() {
  state.animation_Frame++;
  uint16_t hue = (state.animation_Frame * 8) & 0xFFFF; // calculate the hue from frame counter
  uint32_t color = strip.ColorHSV(hue, 255, 255); //converts the hue into RGB with full saturation and brightness
  solidColor((color>>16)&255, (color>>8)&255, color&255); //applies this for all LEDs similiar to a static color or remote control mode
  delay(1);
}

//applies current state of the lamo to the LED Strip
void applyState() {
  if (inTimeSetup) { //Doesn't update if in the Time Setup state 
    return;
  }

  if (!state.power) { //If the power is off turn off the LED and print power 0 to serial for debug
    strip.clear();
    strip.show();
    Serial.println("[APPLY] power=0 → LEDs OFF");
    return;
  }

  if (state.mode == 0) { //State setup for remote control
    solidColor(state.r, state.g, state.b);
    Serial.printf("[APPLY] remote RGB=(%u,%u,%u)\n", state.r, state.g, state.b);
  }
  else if (state.mode == 1) { //State setup for solid colors
    uint8_t* p = staticPresets[state.staticIndex];
    solidColor(p[0], p[1], p[2]);
    Serial.printf("[APPLY] static preset %u (%s)\n",
                  state.staticIndex, staticNames[state.staticIndex]);
  }
  else if (state.mode == 2) { //state set up for dynamic animations
    Serial.printf("[APPLY] dynamic animation %u (%s)\n",
                  state.dynamicIndex, dynamicNames[state.dynamicIndex]);
  }
}

//Loadstate from NV memory function
void loadState() {
  prefs.begin(NS, true);
  state.power = prefs.getBool(K_PWR, state.power);
  state.r = prefs.getUChar(K_R, state.r);
  state.g = prefs.getUChar(K_G, state.g);
  state.b = prefs.getUChar(K_B, state.b);
  state.mode = prefs.getUChar(K_MD, state.mode);
  state.staticIndex = prefs.getUChar(K_SI, state.staticIndex);
  state.dynamicIndex = prefs.getUChar(K_DI, state.dynamicIndex);
  state.animation_Frame = prefs.getULong(K_AF, state.animation_Frame);

  unsigned long savedTime = prefs.getULong(K_TIME, 0);
  if (savedTime > 0) {
    rtc.setTime(savedTime);
    Serial.printf("[RTC] Restored saved time: %02d:%02d:%02d\n", rtc.getHour(), rtc.getMinute(), rtc.getSecond()); //serial debug to state the time
  }
  prefs.end();
}

//Saves the current state to NVS when this function is called
void saveStateNow() {
  prefs.begin(NS, false);
  prefs.putBool(K_PWR, state.power);
  prefs.putUChar(K_R, state.r);
  prefs.putUChar(K_G, state.g);
  prefs.putUChar(K_B, state.b);
  prefs.putUChar(K_MD, state.mode);
  prefs.putUChar(K_SI, state.staticIndex);
  prefs.putUChar(K_DI, state.dynamicIndex);
  prefs.putULong(K_AF, state.animation_Frame);
  prefs.putULong(K_TIME, rtc.getEpoch());
  prefs.end();
  dirty = false;
  Serial.println("[NVS] saved");
}

//Function that draws the main screen
void displayScreenInfo() {
  int hour = rtc.getHour();
  int minute = rtc.getMinute();
  int second = rtc.getSecond();
  int weekday = rtc.getDayofWeek();
  int day = rtc.getDay();
  int month = rtc.getMonth();
  int year = rtc.getYear();

  String timeStr = (hour < 10 ? "0" : "") + String(hour)   + ":" + (minute < 10 ? "0" : "") + String(minute) + ":" + (second < 10 ? "0" : "") + String(second);

  String dateStr = String(dayNames[weekday]).substring(0,3) + ", " + String(monthNames[month]).substring(0,3) + " " + String(day) + ", " + String(year);

  if (!mainInitialDrawDone) { //Prints the intitial Time String when screen is first being written
    Display.txt_FGcolour(WHITE);
    Display.txt_FontID(1);
    Display.txt_MoveCursor(2, 5);
    Display.print(timeStr); //Draws Time

    Display.txt_FGcolour(WHITE);
    Display.txt_FontID(0);
    Display.txt_MoveCursor(4, 0);
    Display.print("                    "); //Clears what is there currently then prints the data 
    Display.txt_MoveCursor(4, 0);
    Display.print(dateStr); //Draws the Date

    Display.txt_FGcolour(YELLOW); //Prints Mode select instructions
    Display.txt_FontID(0);
    Display.txt_MoveCursor(7, 0); Display.print("[1] Power Select");
    Display.txt_MoveCursor(8, 0); Display.print("[2] Static Mode");
    Display.txt_MoveCursor(9, 0); Display.print("[3] Dynamic Mode");
    Display.txt_MoveCursor(10,0); Display.print("[#] Cycle Effect");
        Display.txt_MoveCursor(11,0); Display.print("[*] Time Setup");


    Display.txt_FGcolour(AQUA); //Prints current status
    Display.txt_FontID(0);
    Display.txt_MoveCursor(13, 0);
    if (!state.power) Display.print("Power Off");
    else if (state.mode == 0) Display.print("Remote Control");
    else if (state.mode == 1) Display.print("Static Mode");
    else Display.print("Animation Mode");

    Display.txt_MoveCursor(14, 0); //Updates the  state string with status
    if (state.power && state.mode == 1) Display.print(String(staticNames[state.staticIndex]));
    else if (state.power && state.mode == 2) Display.print(String(dynamicNames[state.dynamicIndex]));

    lastPower = state.power;
    mainInitialDrawDone = true; //Sets the main draw bollean to be true after the intial screen has been drawn
  }
  //Rewrites the Time to the current time only when they are incremented
  if (hour != lastHour || minute != lastMinute || second != lastSecond) {
    Display.txt_FGcolour(WHITE);
    Display.txt_FontID(1);
    Display.txt_MoveCursor(2, 5);
    Display.print(timeStr);
    lastHour = hour;
    lastMinute = minute;
    lastSecond = second;
  }
  //Rewrites the Date to the curretn date when they are incremented
  if (day != lastDay || month != lastMonth || year != lastYear) {
    Display.txt_FGcolour(WHITE);
    Display.txt_FontID(0);
    Display.txt_MoveCursor(4, 0);
    Display.print("                    ");
    Display.txt_MoveCursor(4, 0);
    Display.print(dateStr);
    lastDay = day;
    lastMonth = month;
    lastYear = year;
  }

  if (state.power != lastPower || state.mode != lastModeVal || state.staticIndex != lastStatic || state.dynamicIndex != lastDynamic) { 
    //Check if mode is old and set them to new value
    lastPower = state.power;
    lastModeVal = state.mode;
    lastStatic = state.staticIndex;
    lastDynamic = state.dynamicIndex;

    Display.txt_FGcolour(AQUA);
    Display.txt_FontID(0);

    Display.txt_MoveCursor(13, 0); Display.print("                    "); //Clear the Row
    Display.txt_MoveCursor(14, 0); Display.print("                    "); //Clear the row

    Display.txt_MoveCursor(13, 0);
    if (!state.power) Display.print("Power Off");
    else if (state.mode == 0) Display.print("Remote Control");
    else if (state.mode == 1) Display.print("Static Mode");
    else Display.print("Animation Mode");

    Display.txt_MoveCursor(14, 0);
    if (state.power && state.mode == 1) Display.print(String(staticNames[state.staticIndex]));
    else if (state.power && state.mode == 2) Display.print(String(dynamicNames[state.dynamicIndex]));
  }
}

int mapKeyToDigit(uint8_t k) { //Mapping the keypad for the Time Setup Page
  if (k <= 2) return k + 1; // 0,1,2 on keypad are 1,2,3
  if (k >= 4 && k <= 6) return k; // 4,5,6 are the same
  if (k >= 8 && k <= 10) return k - 1;// 8, 9, 10 on keypad are 7, 8, 9
  if (k == 11) return 0; // 11 on keypad is 0
  return -1;
}
//BLE Callback (Base Code taken from Lab 3)
class RgbWriteCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    String s = c->getValue();
    if (s.length() < 3) return;
    state.r = (uint8_t)s[2];
    state.g = (uint8_t)s[1];
    state.b = (uint8_t)s[0];
    state.power = true;
    state.mode = 0;
    markDirty();
    applyState();
    Serial.printf("[BLE] RGB=(%u,%u,%u)\n", state.r, state.g, state.b);
  }
};

//BLE Server Callback
//Restarts advertising once connection goes down
class MyServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer* pServer) override {
    Serial.println("[BLE] client connected");
  }
  void onDisconnect(BLEServer* pServer) override {
    Serial.println("[BLE] client disconnected — restarting advertising");
    BLEDevice::startAdvertising();
  }
};


static uint16_t lastTouchState = 0;

//This function handles the keypad inputs normally (when not in time setup mode)
void handleTouchKey(uint8_t k) {
  switch(k) {
    case 0: //Power toggle
      state.power = !state.power;
      markDirty();
      applyState();
      break;

    case 1: //Static mode
      state.mode = 1;
      state.staticIndex = 0;
      markDirty();
      applyState();
      break;

    case 2: //Animation mode
      state.mode = 2;
      state.dynamicIndex = 0;
      state.animation_Frame = 0;
      markDirty();
      applyState();
      break;

    case 3: //Cycle static or dynamic options
      if (state.mode == 1) {
        state.staticIndex = (state.staticIndex + 1) % STATIC_COUNT;
      } else if (state.mode == 2) {
        state.dynamicIndex = (state.dynamicIndex + 1) % DYNAMIC_COUNT;
        state.animation_Frame = 0;
      }
      markDirty();
      applyState();
      break;

    case 7: //If Preset 7 is pressed Enter Date/Time Setup
      if (!inTimeSetup) {
        //Loads the current values to the new screen for editing
        origHour = rtc.getHour();
        origMinute = rtc.getMinute();
        origDay = rtc.getDay();
        origMonth = rtc.getMonth() + 1;
        origYear = rtc.getYear();

        tsHour = origHour;
        tsMinute = origMinute;
        tsDay = origDay;
        tsMonth = origMonth;
        tsYear = origYear;

        tsField = TS_MONTH;
        tsFieldBuffer = "";
        starPendingUndo = false;
        lastStarPressMs = 0;
        inTimeSetup = true;
        timeSetupInitialDrawDone = false;
        Serial.println("[TIME_SETUP] Entering Date/Time setup mode");
      }
      break;

    default:
      break;
  }
}

// Tells how many inputs (digits) are required for each field
int fieldRequiredDigits(TimeSetupField f) {
  switch(f) {
    case TS_MONTH: return 2;
    case TS_DAY: return 2;
    case TS_YEAR: return 4;
    case TS_HOUR: return 2;
    case TS_MINUTE: return 2;
    default: return 0;
  }
}

//When this function is called it updated the RTC to the current time
void finishTimeSetup() {
  rtc.setTime(0, tsMinute, tsHour, tsDay, tsMonth, tsYear);
  prefs.begin(NS, false);
  prefs.putULong(K_TIME, rtc.getEpoch());
  prefs.end();

  inTimeSetup = false;

  Display.gfx_Cls();  

  mainInitialDrawDone = false;
  timeSetupInitialDrawDone = false;

  lastHour = lastMinute = lastSecond = -1;
  lastDay = lastMonth = lastYear = -1;
  lastModeVal = 255;
  lastStatic = lastDynamic = 255;

  tsFieldBuffer = "";
  starPendingUndo = false;

  applyState();

  Serial.printf("[TIME_SETUP] Finished and saved: %02d:%02d %02d/%02d/%04d\n", tsHour, tsMinute, tsMonth, tsDay, tsYear);
}

// Called inside time setup to go to the next field
void advanceField() {
  switch(tsField) {
    case TS_MONTH: tsField = TS_DAY; break;
    case TS_DAY: tsField = TS_YEAR; break;
    case TS_YEAR: tsField = TS_HOUR; break;
    case TS_HOUR: tsField = TS_MINUTE; break;
    case TS_MINUTE: tsField = TS_DONE; break;
    default: break;
  }
}
//Function handles the inputs for the time setup
void handleTimeSetupDigit(int d) {
    if (d < 0) return;
    int needed = fieldRequiredDigits(tsField);
    if (tsFieldBuffer.length() < needed) {
        tsFieldBuffer += String(d);
        changedDigitIndex = tsFieldBuffer.length() - 1;
    }
}

//This function is called when # is pressed
//# in time setup is a confirm button is after every field input to save it for ex: after day, month, and year
void handleTimeSetupHash() {
    int req = fieldRequiredDigits(tsField);

    if (tsFieldBuffer.length() == req) {
        int value = tsFieldBuffer.toInt();
        if (tsField == TS_MONTH && value >= 1 && value <= 12) tsMonth = value;
        if (tsField == TS_DAY && value >= 1 && value <= 31) tsDay = value;
        if (tsField == TS_YEAR && value >= 1970 && value <= 2099) tsYear = value;
        if (tsField == TS_HOUR && value >= 0 && value <= 23) tsHour = value;
        if (tsField == TS_MINUTE && value >= 0 && value <= 59) tsMinute = value;
    }
    tsFieldBuffer = "";
    changedDigitIndex = -1;
    starPendingUndo = false;
    advanceField();
    if (tsField == TS_DONE) { //If all fields are entered goes to the end time setup function
        finishTimeSetup();
    }
}

//This function is called if * is pressed. * acts a undo or reset button.
void handleTimeSetupStar() {
    tsFieldBuffer = ""; //Clears current input if * is pressed
    changedDigitIndex = -1;
}

//Handles keypad input conditions for the time setup
void handleTimeSetupKey(uint8_t k) {
  if (!inTimeSetup) return;
  if (k == 7) {
    handleTimeSetupStar();
    return;
  }
  if (k == 3) {
    handleTimeSetupHash();
    return;
  }
  int d = mapKeyToDigit(k);
  if (d >= 0) {
    handleTimeSetupDigit(d);
  }
}

//This function displays the time setup screen
void displayTimeSetup() {
  if (!inTimeSetup) return;

  if (!timeSetupInitialDrawDone) {
    Display.gfx_Cls();

    Display.txt_FGcolour(0x07E0);
    Display.txt_FontID(1);
    Display.txt_MoveCursor(0, 0);
    Display.print("Date/Time Setup");

    Display.txt_FGcolour(YELLOW);
    Display.txt_FontID(0);
    Display.txt_MoveCursor(2, 0);
    Display.print("Use Military Time (HH:MM)");

    Display.txt_MoveCursor(3, 0);
    Display.print("[*] Clear input");

    Display.txt_MoveCursor(4, 0);
    Display.print("[#] Confirm / Next");

    Display.txt_MoveCursor(5, 0);
    Display.print("Invalid = old");

    timeSetupInitialDrawDone = true;
  }

  static unsigned long lastBlink = 0;
  static bool blinkState = true;
  if (millis() - lastBlink >= 500) {
    blinkState = !blinkState;
    lastBlink = millis();
  }

  //Builds editable field with the digits typed and has placeholders also
  auto makeField = [&](int val, TimeSetupField field, int totalDigits) {

    String out = "";
    String valStr = (field == TS_YEAR) ? String(val) : String(val);

    //Adds 4 digits for year and 2 digits for the other fields
    while (field == TS_YEAR && valStr.length() < 4) valStr = "0" + valStr;
    while (field != TS_YEAR && valStr.length() < 2) valStr = "0" + valStr;

    for (int i = 0; i < totalDigits; i++) {

        // If an input is recieved for the current field update the screen to show the change
        if (tsField == field && i < tsFieldBuffer.length()) {
            out += tsFieldBuffer[i];
        }
        //To print the current index digit, flash the the placeholder letter to help shoewcase what is being written to currently
        else if (tsField == field && i == tsFieldBuffer.length()) {
            char placeholder = (field == TS_MONTH) ? 'M' : (field == TS_DAY) ? 'D' : (field == TS_YEAR) ? 'Y' : (field == TS_HOUR) ? 'H' : 'M';
            out += placeholder;
        }
        else {
            out += valStr[i];
        }
    }
    return out;
  };

  String mm = makeField(tsMonth, TS_MONTH, 2);
  String dd = makeField(tsDay, TS_DAY, 2);
  String yy = makeField(tsYear, TS_YEAR, 4);
  String hh = makeField(tsHour, TS_HOUR, 2);
  String mi = makeField(tsMinute, TS_MINUTE, 2);

  //This function displays the time and date strings in time set up
  auto drawDigit = [&](char ch, bool isActive, bool isConfirmed) {

    // Confirmed digit inpputs are displayed with green
    if (isConfirmed) Display.txt_FGcolour(0x07E0);

    //The current cursur digit blinks between AQUA and WHITE.
    else if (isActive) Display.txt_FGcolour(blinkState ? AQUA : WHITE);

    // All other digits stay white.
    else Display.txt_FGcolour(WHITE);

    Display.print(ch);
  };

  Display.txt_FontID(1);
  Display.txt_MoveCursor(7, 0);

  //Displats the month field with current inputs
  //The rest of the for loops do the same for each respective field
  for (int i = 0; i < mm.length(); i++) {
      drawDigit(mm[i], (tsField == TS_MONTH && i == tsFieldBuffer.length()), (tsField == TS_MONTH && i < tsFieldBuffer.length()));
  }
  Display.txt_FGcolour(WHITE); Display.print("/");

  for (int i = 0; i < dd.length(); i++) {
      drawDigit(dd[i], (tsField == TS_DAY && i == tsFieldBuffer.length()), (tsField == TS_DAY && i < tsFieldBuffer.length()));
  }
  Display.txt_FGcolour(WHITE); Display.print("/");

  for (int i = 0; i < yy.length(); i++) {
      drawDigit(yy[i], (tsField == TS_YEAR && i == tsFieldBuffer.length()), (tsField == TS_YEAR && i < tsFieldBuffer.length()));
  }

  Display.txt_MoveCursor(9, 0);

  for (int i = 0; i < hh.length(); i++) {
      drawDigit(hh[i], (tsField == TS_HOUR && i == tsFieldBuffer.length()), (tsField == TS_HOUR && i < tsFieldBuffer.length()));
  }
  Display.txt_FGcolour(WHITE); Display.print(":");

  for (int i = 0; i < mi.length(); i++) {
      drawDigit(mi[i], (tsField == TS_MINUTE && i == tsFieldBuffer.length()), (tsField == TS_MINUTE && i < tsFieldBuffer.length()));
  }
}

static String input;

//Handles Serial input to program the RTC Clock
void handleLine(String ln) {
  ln.trim();

  //Handles time inputs to set hour and minutes on serial
  if (ln.startsWith("time ")) {
    int hh, mm;
    sscanf(ln.c_str(), "time %d %d", &hh, &mm); //Take in the input
    rtc.setTime(0, mm, hh, rtc.getDay(), rtc.getMonth(), rtc.getYear()); //update the rtc
    prefs.begin(NS, false); prefs.putULong(K_TIME, rtc.getEpoch()); prefs.end(); //update nvs
    Serial.printf("[RTC] Time set to %02d:%02d\n", hh, mm); //write back for confirmation
    return;
  }

  //handles date and time setup for serial commands
  if (ln.startsWith("date ")) {
    int year, month, day, hour, minute, second;
    sscanf(ln.c_str(), "date %d %d %d %d %d %d", &year, &month, &day, &hour, &minute, &second);
    rtc.setTime(second, minute, hour, day, month, year);
    prefs.begin(NS, false); prefs.putULong(K_TIME, rtc.getEpoch()); prefs.end();

    int weekday = rtc.getDayofWeek(); //calculate the day of the week
    String suffix = getDaySuffix(day); //calculate the suffix
    Serial.printf("[RTC] Date set to %s, %s %d%s, %d %02d:%02d:%02d\n", dayNames[weekday], monthNames[month - 1], day, suffix.c_str(), year, hour, minute, second);  // write back for confirmation.
    return;
  }
}


//Inside setup we initialized the hardware peripherals and the BLE server
void setup() {
  Serial.begin(9600);

  Wire.begin(20, 21); //Connect and intiliaze the MPR121 Keypad through I2C
  cap.begin(0x5A, &Wire);
  cap.setAutoconfig(true);

  strip.begin(); //Initialize the neopixel led strip
  strip.show();

  hwSerial.begin(9600, SERIAL_8N1, 19, 18); //Starts the serial connection for the ULCD screen
  pinMode(LCD_RESET_PIN, OUTPUT); //Make sure to reset the LCD screen before displaying to make sure the screen is displayed to properly
  digitalWrite(LCD_RESET_PIN, LOW);
  delay(50);
  digitalWrite(LCD_RESET_PIN, HIGH);
  delay(200);
  Display.gfx_ScreenMode(LANDSCAPE); //Print with these confirgurations
  Display.gfx_Cls();

  loadState(); //Loads in the current state stored in non volatile memory
  applyState(); //applies that state

  //Referenced from lab 3 BLE Section
  BLEDevice::init("Gesture_Lamp"); //BLE for Lamp Side
  BLEServer* pServer = BLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());
  BLEService* pService = pServer->createService(SERVICE_UUID);

  pRgbChar = pService->createCharacteristic(RGB_CHAR_UUID,BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  pRgbChar->addDescriptor(new BLE2902());
  pRgbChar->setCallbacks(new RgbWriteCallbacks());
  pRgbChar->setValue("ready");

  pService->start();

  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(SERVICE_UUID);
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();

  lastMode = state.mode; //Saves the new mode as the old mode for the screen updates
  lastAnimSaveMs = millis(); //Initialize the timer for the dynamic animations
}

void loop() {
  while (Serial.available()) { //Takes in serial inputs to update RTC through serial instead (used for debugging but nice feature so keeping)
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n') {
      if (input.length()) { handleLine(input); input = ""; }
    } else {
      input += c;
      if (input.length() > 80) input = "";
    }
  }

  // Reads the current touched state for the keypad
  uint16_t currTouch = cap.touched();
  for (uint8_t i = 0; i < 12; i++) { //Looks for rising edge detections
    if ((currTouch & (1 << i)) && !(lastTouchState & (1 << i))) {
      if (inTimeSetup) {
        handleTimeSetupKey(i);
      } else {
        handleTouchKey(i);
      }
    }
  }
  lastTouchState = currTouch; //saves the last touched state

  // Save the state after debounce is through
  if (dirty && (millis() - lastChangeMs) >= SAVE_DELAY_MS)
    saveStateNow();

  //Dynamic Animations
  if (!inTimeSetup && state.power && state.mode == 2) {
    switch (state.dynamicIndex) {
      case 0: comet_animation(); break;
      case 1: campfire_animation(); break;
      case 2: pulse_animation(); break;
      case 3: rainfall_animation(); break;
      case 4: color_cycle_animation(); break;
    }
    if (millis() - lastAnimSaveMs >= ANIM_SAVE_INTERVAL_MS) {  //Saves the animation state in NVS for dynamic animations periodically
      saveStateNow();
      lastAnimSaveMs = millis();
    }
  }

  if (millis() - lastTimePrintMs >= TIME_PRINT_INTERVAL_MS) { //print the rtc time on serial for debugging
    Serial.printf("[RTC] %02d:%02d:%02d\n", rtc.getHour(), rtc.getMinute(), rtc.getSecond());
    lastTimePrintMs = millis();
  }

  if (millis() - lastDisplayUpdateMs >= DISPLAY_INTERVAL_MS) { //updates the ulcd screen after the interval time has gone off
    if (inTimeSetup) {
      displayTimeSetup();
    } else {
      displayScreenInfo();
    }
    lastDisplayUpdateMs = millis();
  }

  //saves the rtc time to NVS every second
  if (millis() - lastRtcSaveMs >= 60000) {
    prefs.begin(NS, false);
    prefs.putULong(K_TIME, rtc.getEpoch());
    prefs.end();
    lastRtcSaveMs = millis();
  }

  delay(1); //for debugging and to handle load
}
