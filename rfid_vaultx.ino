/*
 * ----------------------------------------------------------------------------
 * This is a MFRC522 library example; see https://github.com/miguelbalboa/rfid
 * for further details and other examples.
 * 
 * NOTE: The library file MFRC522.h has a lot of useful info. Please read it.
 * 
 * Released into the public domain.
 * ----------------------------------------------------------------------------
 * Example sketch/program which will try the most used default keys listed in 
 * https://code.google.com/p/mfcuk/wiki/MifareClassicDefaultKeys to dump the
 * block 0 of a MIFARE RFID card using a RFID-RC522 reader.
 * 
 * Typical pin layout used:
 * -----------------------------------------------------------------------------------------
 *             MFRC522      Arduino       Arduino   Arduino    Arduino          Arduino
 *             Reader/PCD   Uno/101       Mega      Nano v3    Leonardo/Micro   Pro Micro
 * Signal      Pin          Pin           Pin       Pin        Pin              Pin
 * -----------------------------------------------------------------------------------------
 * RST/Reset   RST          9             5         D9         RESET/ICSP-5     RST
 * SPI SS      SDA(SS)      10            53        D10        10               10
 * SPI MOSI    MOSI         11 / ICSP-4   51        D11        ICSP-4           16
 * SPI MISO    MISO         12 / ICSP-1   50        D12        ICSP-1           14
 * SPI SCK     SCK          13 / ICSP-3   52        D13        ICSP-3           15
 *
 * More pin layouts for other boards can be found here: https://github.com/miguelbalboa/rfid#pin-layout
 *
 */

#include <SPI.h>
#include <MFRC522.h>
#include <U8g2lib.h>
#include <Wire.h>   // OLED uses A4 (SDA) and A5 (SCL) automatically
#include <Servo.h>  // servo lock

#define RST_PIN         9           // Configurable, see typical pin layout above
#define SS_PIN          10          // Configurable, see typical pin layout above

String mydecrfidcard = "";
MFRC522 mfrc522(SS_PIN, RST_PIN);   // Create MFRC522 instance.

// Servo lock
#define SERVO_PIN       6           // servo signal wire
#define LOCKED_ANGLE    0           // change if your lock needs a different angle
#define UNLOCKED_ANGLE  90
Servo lockServo;

// OLED: SSD1306 128x64, hardware I2C (A4 = SDA, A5 = SCL), page buffer to save RAM.
// If your screen is 128x32, use this line instead:
// U8G2_SSD1306_128X32_UNIVISION_1_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);
U8G2_SSD1306_128X64_NONAME_1_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

// ======================= VAULT-X display system =======================
#define PROJECT_NAME "SAHIB SYS"   // <-- change this text to rename the project
#define KNOB_OFF 47              // toggle knob position when locked
#define KNOB_ON  81              // toggle knob position when unlocked

bool isUnlocked = false;         // lock state (starts locked)
int  knobX = KNOB_OFF;
char lastWho[20] = "";           // text shown on the bottom line
unsigned long lastFrame = 0;
int  scanPos = 6, scanDir = 1;   // moving scanner bar
byte wrongTries = 0;             // wrong cards in a row

void setWho(const char *w) {
    strncpy(lastWho, w, sizeof(lastWho) - 1);
    lastWho[sizeof(lastWho) - 1] = 0;
}

// Centered text (set the font first)
void drawCentered(int y, const char *t) {
    u8g2.drawStr((128 - u8g2.getStrWidth(t)) / 2, y, t);
}

// Main screen: box, title, toggle switch, scanner bar, bottom text
void drawUI(int kx, const char *who, int scan) {
    bool on = (kx >= 64);
    u8g2.firstPage();
    do {
        u8g2.setDrawColor(1);
        u8g2.drawRFrame(0, 0, 128, 64, 4);              // box around the screen
        u8g2.setFont(u8g2_font_ncenB10_tr);
        drawCentered(15, on ? "UNLOCKED" : "LOCKED");
        if (on) {
            u8g2.drawRBox(34, 20, 60, 26, 13);          // filled switch
            u8g2.setDrawColor(0);
            u8g2.drawDisc(kx, 33, 9);                   // knob
            if (kx >= KNOB_ON) { u8g2.setFont(u8g2_font_6x10_tr); u8g2.drawStr(42, 37, "ON"); }
            u8g2.setDrawColor(1);
        } else {
            u8g2.drawRFrame(34, 20, 60, 26, 13);        // empty switch
            u8g2.drawDisc(kx, 33, 9);                   // knob
            if (kx <= KNOB_OFF) { u8g2.setFont(u8g2_font_6x10_tr); u8g2.drawStr(64, 37, "OFF"); }
        }
        if (scan >= 0) {                                // scanner bar
            u8g2.drawHLine(6, 50, 116);
            u8g2.drawBox(scan, 49, 16, 3);
        }
        u8g2.setFont(u8g2_font_6x10_tr);
        drawCentered(61, who);
    } while (u8g2.nextPage());
}

// Smoothly slide the toggle knob to the new position
void slideTo(int target) {
    int x = knobX;
    while (x != target) {
        x = (target > x) ? min(x + 6, target) : max(x - 6, target);
        drawUI(x, lastWho, -1);
    }
    knobX = target;
}

// Boot splash with a loading bar
void showSplash() {
    for (int p = 0; p <= 100; p += 4) {
        u8g2.firstPage();
        do {
            u8g2.setDrawColor(1);
            u8g2.drawRFrame(0, 0, 128, 64, 4);
            u8g2.setFont(u8g2_font_ncenB14_tr);
            drawCentered(30, PROJECT_NAME);
            u8g2.setFont(u8g2_font_6x10_tr);
            drawCentered(44, "SECURE ACCESS");
            u8g2.drawFrame(14, 50, 100, 7);
            u8g2.drawBox(16, 52, (96 * p) / 100, 3);
        } while (u8g2.nextPage());
    }
    delay(300);
}

// 3 wrong cards in a row: lock, flash screen + LED
void alarmLockout() {
    lockServo.write(LOCKED_ANGLE);
    isUnlocked = false;
    knobX = KNOB_OFF;
    for (byte i = 0; i < 8; i++) {
        bool inv = (i % 2 == 0);
        digitalWrite(7, inv ? HIGH : LOW);
        u8g2.firstPage();
        do {
            if (inv) { u8g2.setDrawColor(1); u8g2.drawBox(0, 0, 128, 64); u8g2.setDrawColor(0); }
            else     { u8g2.setDrawColor(1); }
            u8g2.setFont(u8g2_font_ncenB14_tr);
            drawCentered(30, "ALARM!");
            u8g2.setFont(u8g2_font_6x10_tr);
            drawCentered(50, "3 WRONG CARDS");
        } while (u8g2.nextPage());
        delay(250);
    }
    u8g2.setDrawColor(1);
    digitalWrite(7, LOW);
    setWho("System locked");
}
// =====================================================================

// Number of known default keys (hard-coded)
// NOTE: Synchronize the NR_KNOWN_KEYS define with the defaultKeys[] array
#define NR_KNOWN_KEYS   8
// Known keys, see: https://code.google.com/p/mfcuk/wiki/MifareClassicDefaultKeys
byte knownKeys[NR_KNOWN_KEYS][MFRC522::MF_KEY_SIZE] =  {
    {0xff, 0xff, 0xff, 0xff, 0xff, 0xff}, // FF FF FF FF FF FF = factory default
    {0xa0, 0xa1, 0xa2, 0xa3, 0xa4, 0xa5}, // A0 A1 A2 A3 A4 A5
    {0xb0, 0xb1, 0xb2, 0xb3, 0xb4, 0xb5}, // B0 B1 B2 B3 B4 B5
    {0x4d, 0x3a, 0x99, 0xc3, 0x51, 0xdd}, // 4D 3A 99 C3 51 DD
    {0x1a, 0x98, 0x2c, 0x7e, 0x45, 0x9a}, // 1A 98 2C 7E 45 9A
    {0xd3, 0xf7, 0xd3, 0xf7, 0xd3, 0xf7}, // D3 F7 D3 F7 D3 F7
    {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff}, // AA BB CC DD EE FF
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00}  // 00 00 00 00 00 00
};

/*
 * Initialize.
 */
void setup() {
    pinMode(7,OUTPUT);
    Serial.begin(9600);         // Initialize serial communications with the PC
    while (!Serial);            // Do nothing if no serial port is opened (added for Arduinos based on ATMEGA32U4)
    SPI.begin();                // Init SPI bus
    mfrc522.PCD_Init();         // Init MFRC522 card
    lockServo.attach(SERVO_PIN);        // Init servo
    lockServo.write(LOCKED_ANGLE);      // start locked
    u8g2.begin();               // Init OLED
    Wire.setClock(400000);              // faster OLED updates
    showSplash();                       // VAULT-X boot screen
    setWho("Scan a card");
    drawUI(knobX, lastWho, scanPos);
    Serial.println(F("Try the most used default keys to print block 0 of a MIFARE PICC."));
}

/*
 * Helper routine to dump a byte array as hex values to Serial.
 */
void dump_byte_array(byte *buffer, byte bufferSize) {
    for (byte i = 0; i < bufferSize; i++) {
        Serial.print(buffer[i] < 0x10 ? " 0" : " ");
        Serial.print(buffer[i], HEX);
        mydecrfidcard += buffer[i];
    }
}

/*
 * Try using the PICC (the tag/card) with the given key to access block 0.
 * On success, it will show the key details, and dump the block data on Serial.
 *
 * @return true when the given key worked, false otherwise.
 */
bool try_key(MFRC522::MIFARE_Key *key)
{
    bool result = false;
    byte buffer[18];
    byte block = 0;
    MFRC522::StatusCode status;

    // Serial.println(F("Authenticating using key A..."));
    status = mfrc522.PCD_Authenticate(MFRC522::PICC_CMD_MF_AUTH_KEY_A, block, key, &(mfrc522.uid));
    if (status != MFRC522::STATUS_OK) {
        // Serial.print(F("PCD_Authenticate() failed: "));
        // Serial.println(mfrc522.GetStatusCodeName(status));
        return false;
    }

    // Read block
    byte byteCount = sizeof(buffer);
    status = mfrc522.MIFARE_Read(block, buffer, &byteCount);
    if (status != MFRC522::STATUS_OK) {
        // Serial.print(F("MIFARE_Read() failed: "));
        // Serial.println(mfrc522.GetStatusCodeName(status));
    }
    else {
        // Successful read
        result = true;
        Serial.print(F("Success with key:"));
        dump_byte_array((*key).keyByte, MFRC522::MF_KEY_SIZE);
        Serial.println();
        // Dump block data
        Serial.print(F("Block ")); Serial.print(block); Serial.print(F(":"));
        dump_byte_array(buffer, 16);
        Serial.println();
    }
    Serial.println();

    mfrc522.PICC_HaltA();       // Halt PICC
    mfrc522.PCD_StopCrypto1();  // Stop encryption on PCD
    return result;
}

/*
 * Main loop.
 */
void loop() {
    // Idle animation: moving scanner bar (about 15 frames per second)
    if (millis() - lastFrame > 60) {
        lastFrame = millis();
        scanPos += scanDir * 8;
        if (scanPos >= 106) { scanPos = 106; scanDir = -1; }
        if (scanPos <= 6)   { scanPos = 6;   scanDir = 1; }
        drawUI(knobX, lastWho, scanPos);
    }

    // Reset the loop if no new card present on the sensor/reader. This saves the entire process when idle.
    if ( ! mfrc522.PICC_IsNewCardPresent())
        return;

    // Select one of the cards
    if ( ! mfrc522.PICC_ReadCardSerial())
        return;

    // Show some details of the PICC (that is: the tag/card)
    Serial.print(F("Card UID:"));
    dump_byte_array(mfrc522.uid.uidByte, mfrc522.uid.size);

    if(mydecrfidcard == "9018517379"){        // white card: each scan toggles lock / unlock
       wrongTries = 0;
       setWho("White card");
       if (!isUnlocked) {
         digitalWrite(7,HIGH);
         lockServo.write(UNLOCKED_ANGLE);     // unlock
         isUnlocked = true;
         slideTo(KNOB_ON);
       } else {
         digitalWrite(7,LOW);
         lockServo.write(LOCKED_ANGLE);       // lock
         isUnlocked = false;
         slideTo(KNOB_OFF);
       }
     } else {
         wrongTries++;
         if (wrongTries >= 3) {
             alarmLockout();
             wrongTries = 0;
         } else {
             snprintf(lastWho, sizeof(lastWho), "Denied %d/3", wrongTries);
         }
     }
    Serial.println();
    Serial.print(F("PICC type: "));
    MFRC522::PICC_Type piccType = mfrc522.PICC_GetType(mfrc522.uid.sak);
    Serial.println(mfrc522.PICC_GetTypeName(piccType));
    
    // Try the known default keys
    MFRC522::MIFARE_Key key;
    for (byte k = 0; k < NR_KNOWN_KEYS; k++) {
        // Copy the known key into the MIFARE_Key structure
        for (byte i = 0; i < MFRC522::MF_KEY_SIZE; i++) {
            key.keyByte[i] = knownKeys[k][i];
        }
        // Try the key
        if (try_key(&key)) {
            // Found and reported on the key and block,
            // no need to try other keys for this PICC
            break;
        }
        
        // http://arduino.stackexchange.com/a/14316
        if ( ! mfrc522.PICC_IsNewCardPresent())
            break;
        if ( ! mfrc522.PICC_ReadCardSerial())
            break;
    }
mydecrfidcard = "";
}