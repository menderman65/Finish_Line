
/* 4-Lane Race Timer
   - 4 x TM1637 4-digit displays (one per lane)
   - 4 x TEMT6000 analog light sensors (A0..A3)
   - Optional START button to begin the race (active LOW)
   - Shows each lane elapsed time (SS.hh) on its own display
   - Detects finish when light drops below threshold (adjustable)
   - Blinks place number briefly when lane finishes
   Requires: TM1637 library (e.g. avishorp/TM1637)
*/

#include <TM1637Display.h>

// ---------- CONFIG ----------
const uint8_t NUM_LANES = 4;

// TM1637 pins for each lane (CLK, DIO) - data lines to displays
const uint8_t dispCLK[NUM_LANES] = {2, 4, 6, 8};
const uint8_t dispDIO[NUM_LANES] = {3, 5, 7, 9};

// TEMT6000 analog pins for lanes - Input pins from sensors
const uint8_t sensorPin[NUM_LANES] = {A3, A2, A1, A0};

// Thresholds for detecting when object passes (analog 0..1023).
// TEMT6000 reading will drop when covered; adjust thresholds per lane after testing.
int threshold[NUM_LANES] = {100, 100, 100, 100}; // lower = darker; set by calibration - Colin notes: 200's were too high, trying 100.

// Debounce / stable time (ms) after detecting a finish to avoid double triggers
const unsigned long FINISH_DEBOUNCE_MS = 150;

// Optional start button (active LOW). Set to -1 to auto-start on power-up.
const int START_BUTTON_PIN = 10;
bool useStartButton = true;


// How long to blink place number on the display after finish (ms)
const unsigned long PLACE_BLINK_MS = 15000;

// ---------- END CONFIG ----------

TM1637Display displays[NUM_LANES] = {
  TM1637Display(dispCLK[0], dispDIO[0]),
  TM1637Display(dispCLK[1], dispDIO[1]),
  TM1637Display(dispCLK[2], dispDIO[2]),
  TM1637Display(dispCLK[3], dispDIO[3])
};

unsigned long startMillis = 0;
bool raceRunning = false;

bool finished[NUM_LANES];
unsigned long finishTimeMs[NUM_LANES];   // millis relative to start
unsigned long lastDetectTime[NUM_LANES]; // for debounce
unsigned long finishAnnounceMillis[NUM_LANES]; // when finished, record announce time

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println(F("\n4-Lane Race Timer"));

  // Initialize displays
  for (uint8_t i = 0; i < NUM_LANES; ++i) {
    displays[i].setBrightness(0x0c); // max brightness (0x00..0x0f)
    displays[i].clear();
    displays[i].showNumberDec(0, true, 4, 0);
    finished[i] = false;
    finishTimeMs[i] = 0;
    lastDetectTime[i] = 0;
    finishAnnounceMillis[i] = 0;
  }

  // Sensor pins are analog inputs (no pinMode needed)
  if (useStartButton && START_BUTTON_PIN >= 0) {
    pinMode(START_BUTTON_PIN, INPUT_PULLUP);
    Serial.println(F("Using START button (active LOW)."));
  } else {
    useStartButton = false;
    Serial.println(F("Auto-start enabled."));
    startRace();
  }

  Serial.println(F("Calibrate thresholds by watching sensor readings on Serial."));
}

void loop() {
  // If waiting for start button
  if (!raceRunning) {
    if (useStartButton && START_BUTTON_PIN >= 0) {
      if (digitalRead(START_BUTTON_PIN) == LOW) {
        delay(30); // simple debounce for button
        if (digitalRead(START_BUTTON_PIN) == LOW) {
          startRace();
          while (digitalRead(START_BUTTON_PIN) == LOW) delay(10); // wait release
        }
      }
    }
    // If not using button, raceRunning already started in setup
  }

  unsigned long now = millis();

  // Read sensors and detect finish per lane
  for (uint8_t lane = 0; lane < NUM_LANES; ++lane) {
    if (!raceRunning) continue;
    if (finished[lane]) {
      // show place blink for initial PLACE_BLINK_MS after finish
      if (now - finishAnnounceMillis[lane] < PLACE_BLINK_MS) {
        // Show place number on left digit (we'll blink it)
        int place = getPlaceForLane(lane);
        // Construct a small number to show: place on left digit, then three blanks
        // We'll create a display pattern: place followed by dashes for clarity
        // showNumberDecEx expects an integer, but to force leftmost digit only, we'll form:
        // e.g., place=1 -> show "1---" by showing 1000 with segments for dashes not trivial.
        // Simpler: show the place as a single digit centered:  _ p _ _
        // We'll implement by using showNumberDec with leading zeros off and offset.
        // showNumberDecEx can't show blanks easily, so simply show the place as number in leftmost:
        displays[lane].clear();
        // Create raw segments for digits: easiest way is to display place as small integer on whole 4-digit area:
        // multiply place by 1000 so it appears at leftmost digit (e.g., 1 -> 1000)
        displays[lane].showNumberDec(place, false, 4, 0);
      } else {
        // show frozen finish time
        showTimeOnDisplay(lane, finishTimeMs[lane]);
      }
      continue;
    }

    int reading = analogRead(sensorPin[lane]); // 0..1023
    // Optional: print sensor values for calibration by uncommenting:
    // Serial.print("Lane "); Serial.print(lane+1); Serial.print(" reading: "); Serial.println(reading);

    // We expect TEMT6000 reading to drop when an object passes (blocking light).
    if (reading < threshold[lane]) {
      // only accept as finish if not triggered recently
      if (now - lastDetectTime[lane] > FINISH_DEBOUNCE_MS) {
        // Record finish
        finished[lane] = true;
        finishTimeMs[lane] = now - startMillis;
        finishAnnounceMillis[lane] = now;
        Serial.print("Lane "); Serial.print(lane+1);
        Serial.print(" finished at ");
        Serial.print(finishTimeMs[lane] / 1000.0, 3);
        Serial.println(" s");
        printLeaderboard();
      }
      lastDetectTime[lane] = now;
    } else {
      // still running -> show running elapsed time
      unsigned long elapsed = now - startMillis;
      showTimeOnDisplay(lane, elapsed);
    }
  }

  // Check if all finished
  if (raceRunning && allFinished()) {
    raceRunning = false;
    Serial.println(F("Race complete! Final places:"));
    printLeaderboard();
    // keep final times displayed (already handled in per-lane logic)
  }

  // small loop delay to reduce CPU usage
  delay(20);
}

// ---------- Helpers ----------

void startRace() {
  Serial.println(F("=== RACE START ==="));
  for (uint8_t i = 0; i < NUM_LANES; ++i) {
    finished[i] = false;
    finishTimeMs[i] = 0;
    finishAnnounceMillis[i] = 0;
    lastDetectTime[i] = 0;
    displays[i].clear();
  }
  startMillis = millis();
  raceRunning = true;
}

bool allFinished() {
  for (uint8_t i = 0; i < NUM_LANES; ++i) if (!finished[i]) return false;
  return true;
}

// Convert milliseconds to seconds.hundredths and display on the 4-digit TM1637 as SS.hh
void showTimeOnDisplay(uint8_t lane, unsigned long ms) {
  // cap display at 99.99 s (4-digit limitation SS.hh)
  unsigned long centis = ms / 10; // hundredths of a second
  if (centis > 9999) centis = 9999; // max displayable 99.99
  // integer seconds/hundredths: display as SS.hh -> e.g., 12.34 -> 1234 as integer
  uint16_t dispVal = (uint16_t)centis; // 0..9999
  // Show number with decimal point between digits 2 and 3: dot mask 0b01000000 sets the 3rd digit dot usually.
  // The TM1637Display library's showNumberDecEx uses a dots bitmask. To show decimal after 2 digits (SS.hh),
  // we set the dot on the 2nd digit from the right. Using 0b01000000 is standard for the TM1637Display examples.
  const uint8_t DOT_MASK = 0b01000000;
  displays[lane].showNumberDecEx(dispVal, DOT_MASK, true, 4, 0);
}

// Return place (1..4) for a finished lane, 0 if not finished
int getPlaceForLane(uint8_t lane) {
  if (!finished[lane]) return 0;
  // Build a sorted list of finished lanes
  uint8_t idx[NUM_LANES];
  for (uint8_t i = 0; i < NUM_LANES; ++i) idx[i] = i;
  // Sort idx by finishTimeMs ascending (simple bubble sort small array)
  for (uint8_t i = 0; i < NUM_LANES-1; ++i) {
    for (uint8_t j = i+1; j < NUM_LANES; ++j) {
      if (!finished[idx[i]] && finished[idx[j]]) {
        // move j earlier if i not finished but j finished
        uint8_t tmp = idx[i]; idx[i] = idx[j]; idx[j] = tmp;
      } else if (finished[idx[i]] && finished[idx[j]]) {
        if (finishTimeMs[idx[i]] > finishTimeMs[idx[j]]) {
          uint8_t tmp = idx[i]; idx[i] = idx[j]; idx[j] = tmp;
        }
      }
    }
  }
  // find lane in sorted idx and compute place among finished ones
  int place = 0;
  for (uint8_t k = 0; k < NUM_LANES; ++k) {
    if (finished[idx[k]]) {
      place++;
      if (idx[k] == lane) return place;
    }
  }
  return 0;
}

void printLeaderboard() {
  // Create array of indices and sort by finishTimeMs (finished first)
  struct Pair { uint8_t lane; unsigned long t; bool fin; };
  Pair arr[NUM_LANES];
  for (uint8_t i=0;i<NUM_LANES;++i) { arr[i].lane = i; arr[i].t = finishTimeMs[i]; arr[i].fin = finished[i]; }
  // Sort: finished lanes by time asc; then unfinished
  for (uint8_t i=0;i<NUM_LANES-1;++i) {
    for (uint8_t j=i+1;j<NUM_LANES;++j) {
      if (!arr[i].fin && arr[j].fin) {
        Pair tmp = arr[i]; arr[i]=arr[j]; arr[j]=tmp;
      } else if (arr[i].fin && arr[j].fin && arr[i].t > arr[j].t) {
        Pair tmp = arr[i]; arr[i]=arr[j]; arr[j]=tmp;
      }
    }
  }
  for (uint8_t k=0;k<NUM_LANES;++k) {
    Serial.print(k+1); Serial.print(". Lane ");
    Serial.print(arr[k].lane+1);
    if (arr[k].fin) {
      Serial.print("  time=");
      Serial.print(arr[k].t / 1000.0, 3);
      Serial.println(" s");
    } else {
      Serial.println("  (not finished)");
    }
  }
  Serial.println();
}

/* --- Notes & tuning ---
 - If readings float a lot, use moving average or change FINISH_DEBOUNCE_MS.
 - To calibrate threshold for each lane:
    Add a debug print of analogRead(sensorPin[i]) inside loop and watch Serial while
    a lane is idle (light) and when someone covers the sensor. Set threshold in config
    between those two stable values (roughly halfway).
 - The TEMT6000 output depends on ambient light and the height/distance of the passing object.
 - To change the display behaviour (show place longer or different format), tweak PLACE_BLINK_MS and showTimeOnDisplay.
*/
