#include <BleKeyboard.h>
#if defined(USE_NIMBLE)
#include <NimBLEDevice.h>
#else
#include <BLEDevice.h>
#endif

BleKeyboard bleKeyboard("VanlynOke Midi Keypad");

constexpr uint8_t ROW_COUNT = 5;
constexpr uint8_t COL_COUNT = 5;
constexpr uint32_t DEBOUNCE_MS = 30;

const uint8_t rowPins[ROW_COUNT] = {0, 1, 2, 3, 4};
const uint8_t colPins[COL_COUNT] = {5, 6, 7, 8, 9};

struct ButtonState {
  bool rawPressed = false;
  bool stablePressed = false;
  uint32_t changedAt = 0;
};

ButtonState buttons[ROW_COUNT][COL_COUNT];
bool pressedNow[ROW_COUNT][COL_COUNT];
bool wasConnected = false;
uint32_t lastStatusAt = 0;

void sendKeyboardKey(uint8_t key) {
  bleKeyboard.releaseAll();
  delay(30);
  bleKeyboard.press(key);
  delay(50);
  bleKeyboard.releaseAll();
  delay(50);
}

void sendMediaKey(const uint8_t key[2]) {
  bleKeyboard.releaseAll();
  delay(30);
  bleKeyboard.press(key);
  delay(50);
  bleKeyboard.releaseAll();
  delay(50);
}


// ---------------- MULTI-TAP (number-first, deferred send) ----------------
// The character is NOT sent immediately. It is sent once the 700ms timeout
// passes or another key is pressed. This does not depend on Backspace, so it
// works on any device (TV box, phone, PC).
constexpr uint32_t MULTITAP_TIMEOUT_MS = 700;
constexpr uint8_t STOP_DELETE_IDX = 16;   // row 4, col 2

// Cycle per key: number first, then letters. Index = row * 5 + col
const char *multiTapChars(uint8_t idx) {
  switch (idx) {
    case 1:  return "1ABC";
    case 2:  return "2DEF";
    case 3:  return "3GHI";
    case 6:  return "4JKL";
    case 7:  return "5MNO";
    case 8:  return "6PQR";
    case 11: return "7STU";
    case 12: return "8VWX";
    case 13: return "9YZ";
    case 17: return "0 ";      // 0 -> Space
    default: return nullptr;
  }
}

int8_t   pendingIdx = -1;      // key waiting to be sent (-1 = none)
uint8_t  pendingPos = 0;       // position in its cycle
uint32_t pendingAt  = 0;       // time of last press of that key

bool isMultiTapKey(uint8_t idx) {
  return idx == STOP_DELETE_IDX || multiTapChars(idx) != nullptr;
}

// Send the waiting character / action now
void commitPending() {
  if (pendingIdx < 0) return;

  if (pendingIdx == STOP_DELETE_IDX) {
    if (pendingPos == 0) {
      Serial.println("Multi-tap send: STOP");
      sendMediaKey(KEY_MEDIA_STOP);
    } else {
      Serial.println("Multi-tap send: DELETE");
      sendKeyboardKey(KEY_BACKSPACE);
    }
  } else {
    const char *chars = multiTapChars(pendingIdx);
    Serial.printf("Multi-tap send: '%c'\n", chars[pendingPos]);
    sendKeyboardKey((uint8_t)chars[pendingPos]);
  }
  pendingIdx = -1;
}

void multiTapPress(uint8_t idx) {
  const uint32_t now = millis();

  if (pendingIdx == idx && (now - pendingAt) < MULTITAP_TIMEOUT_MS) {
    // Same key again within 700ms: go to the next one in the cycle
    if (idx == STOP_DELETE_IDX) {
      pendingPos = 1;                                  // Stop -> Delete
    } else {
      pendingPos = (pendingPos + 1) % strlen(multiTapChars(idx));
    }
  } else {
    commitPending();                                   // send previous key first
    pendingIdx = idx;
    pendingPos = 0;
  }
  pendingAt = now;

  if (idx == STOP_DELETE_IDX) {
    Serial.printf("Multi-tap: STOP/DELETE, position %u\n", pendingPos);
  } else {
    Serial.printf("Multi-tap: '%c'\n", multiTapChars(idx)[pendingPos]);
  }
}
// ----------------------------------------------------------

void sendButtonKey(uint8_t row, uint8_t col) {
  const uint8_t idx = row * COL_COUNT + col;

  if (isMultiTapKey(idx)) {
    multiTapPress(idx);
    return;
  }

  // Any other key: first send the waiting multi-tap character
  commitPending();

  switch (idx) {
    case 0:  sendKeyboardKey(KEY_TAB); break;                    // Move focus toward Settings
    case 1:  sendKeyboardKey('1'); break;
    case 2:  sendKeyboardKey('2'); break;
    case 3:  sendKeyboardKey('3'); break;
    case 4:  sendKeyboardKey(KEY_F2); break;                    // Melody

    case 5:  sendMediaKey(KEY_MEDIA_VOLUME_UP); break;           // Vol+
    case 6:  sendKeyboardKey('4'); break;
    case 7:  sendKeyboardKey('5'); break;
    case 8:  sendKeyboardKey('6'); break;
    case 9:  sendKeyboardKey(KEY_F6); break;                    // Temp+ in SongHub

    case 10: sendMediaKey(KEY_MEDIA_VOLUME_DOWN); break;        // Vol-
    case 11: sendKeyboardKey('7'); break;
    case 12: sendKeyboardKey('8'); break;
    case 13: sendKeyboardKey('9'); break;
    case 14: sendKeyboardKey(KEY_F5); break;                     // Temp- in SongHub

    case 15: sendMediaKey(KEY_MEDIA_NEXT_TRACK); break;          // Next Song
    case 16: sendMediaKey(KEY_MEDIA_STOP); break;                // Stop/Cancel
    case 17: sendKeyboardKey('0'); break;
    case 18: sendMediaKey(KEY_MEDIA_PLAY_PAUSE); break;          // Play/Pause
    case 19: sendKeyboardKey(KEY_RETURN); break;                 // Reserve / add selected music

    case 20: sendKeyboardKey(KEY_LEFT_ARROW); break;             // Left / settings navigation
    case 21: sendKeyboardKey(KEY_UP_ARROW); break;               // Up / settings navigation
    case 22: sendKeyboardKey(KEY_RETURN); break;                 // Select / OK
    case 23: sendKeyboardKey(KEY_DOWN_ARROW); break;             // Down / settings navigation
    case 24: sendKeyboardKey(KEY_RIGHT_ARROW); break;            // Right / settings navigation
  }
}

void scanMatrix() {
  for (uint8_t row = 0; row < ROW_COUNT; ++row) {
    for (uint8_t col = 0; col < COL_COUNT; ++col) {
      pressedNow[row][col] = false;
    }
  }

  for (uint8_t col = 0; col < COL_COUNT; ++col) {
    digitalWrite(colPins[col], LOW);
    pinMode(colPins[col], OUTPUT);
    delayMicroseconds(30);

    for (uint8_t row = 0; row < ROW_COUNT; ++row) {
      pressedNow[row][col] = digitalRead(rowPins[row]) == LOW;
    }

    pinMode(colPins[col], INPUT_PULLUP);
  }
}

void setup() {
  Serial.begin(115200);

  for (uint8_t row = 0; row < ROW_COUNT; ++row) {
    pinMode(rowPins[row], INPUT_PULLUP);
  }

  // Keep inactive matrix columns pulled high to avoid floating input paths.
  for (uint8_t col = 0; col < COL_COUNT; ++col) {
    pinMode(colPins[col], INPUT_PULLUP);
  }

  bleKeyboard.begin();

  // FIX: the 21-character name does not fit in the 31-byte advertising packet
  // together with flags/appearance/UUID, so the device could silently stop
  // advertising. Move the name to the scan response and restart advertising.
  BLEAdvertising *adv = BLEDevice::getAdvertising();
  adv->stop();
  adv->setScanResponse(true);
  adv->start();

  // Stronger BLE signal (Super Mini's small antenna has short range)
  esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, ESP_PWR_LVL_P9);
  esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_DEFAULT, ESP_PWR_LVL_P9);

  Serial.print("Bluetooth MAC: ");
  Serial.println(BLEDevice::getAddress().toString().c_str());
}

void loop() {
  scanMatrix();
  const uint32_t now = millis();
  const bool connected = bleKeyboard.isConnected();

  if (connected != wasConnected) {
    wasConnected = connected;
    Serial.println(connected ? "BLE connected" : "BLE disconnected");
    pendingIdx = -1;  // discard unsent multi-tap character

    if (!connected) {
      // FIX: always advertise again after a disconnect so it can reconnect
      delay(300);
      BLEDevice::getAdvertising()->start();
      Serial.println("Advertising restarted");
    }
  }

  if (now - lastStatusAt >= 2000) {
    lastStatusAt = now;
    Serial.printf("BLE status: %s\n", connected ? "connected" : "not connected");
  }

  // Multi-tap timeout: send the waiting character after 700ms
  if (pendingIdx >= 0 && (now - pendingAt) >= MULTITAP_TIMEOUT_MS) {
    if (connected) {
      commitPending();
    } else {
      pendingIdx = -1;
    }
  }

  for (uint8_t row = 0; row < ROW_COUNT; ++row) {
    for (uint8_t col = 0; col < COL_COUNT; ++col) {
      ButtonState &button = buttons[row][col];
      const bool current = pressedNow[row][col];

      if (current != button.rawPressed) {
        button.rawPressed = current;
        button.changedAt = now;
      }

      if (button.stablePressed != button.rawPressed &&
          now - button.changedAt >= DEBOUNCE_MS) {
        button.stablePressed = button.rawPressed;
        if (button.stablePressed) {
          Serial.printf("Button detected: row %u, column %u; BLE %s\n",
                        row + 1, col + 1, connected ? "connected" : "not connected");
          if (connected) {
            sendButtonKey(row, col);
          }
        }
      }
    }
  }

  delay(5);
}
