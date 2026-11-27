// ESP32 PLC : point d'entrée du firmware. Le moteur reste à écrire.
#include <Arduino.h>

void setup()
{
    Serial.begin(115200);
}

void loop()
{
    delay(1000);
}
