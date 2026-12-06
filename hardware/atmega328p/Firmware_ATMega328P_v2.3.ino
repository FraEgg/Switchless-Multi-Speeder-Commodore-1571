/*
#########################################################################################
#                                                                                       #
#  ROM switcher sketch for CBM disk drives                                              #
#  To be used with Switchless Floppy Drive 8x Multi Floppy Speeder for the Commodore    #
#  1541 Disk Drive by Frank Eggen                                                       #
#  Code by Per Bengtsson (https://github.com/RetroNynjah                                #
#                                                                                       #
#  Version 2.3                                                                          #
#  https://github.com/FraEgg                                                            #
#                                                                                       #
#########################################################################################

  Version 2.3 does the same as version 2.2b (sketch version 1.0a), only faster:

  - The pin change interrupt is three to four times shorter and saves no registers
    that it does not use. It takes the data byte itself, directly after the rising
    edge of R/W, instead of leaving that to the main loop.
  - The timer interrupt of the Arduino core (millis) is switched off. It delayed the
    sampling by several microseconds once per millisecond.
  - 8 bit variables instead of 16 bit ones, constants instead of variables.
  - The byte counter is set back to zero after a ROM switch. Version 2.2b left it at
    6 and compared the next byte with memory behind the search string.

  Commands, LED blinking, times, buttons and the EEPROM cell are unchanged.
*/

#include <EEPROM.h>
#include <util/delay.h>

// searchString is the command that is used for switching ROM.
// It is passed by the drive in reverse order so the variable should be reversed too.
// The command should be preceded by a ROM number between 1 and <romCount> when used.
// The below reversed searchString in hex ascii is MORNR@ which is specified like this on the C64: 1@RNROM, 2@RNROM and so on.
// 0@RNROM resets the drive and switches the command off until the next power-on.
static const uint8_t searchString[] = {0x4D,0x4F,0x52,0x4E,0x52,0x40};
static const uint8_t commandLength = sizeof(searchString);
static const uint8_t romCount = 8;


// pin definitions
static const uint8_t resetPin = 11;   // PB3, reset of the drive (open drain)
static const uint8_t rwPin = 13;      // PB5, R/W of the 6502
static const uint8_t ledPin = A0;     // PC0
static const uint8_t rstRomPin = A4;  // PC4
static const uint8_t selRomPin = A5;  // PC5

// The data pins PD0-PD7 are not connected to the data bus itself but to the outputs of
// the latch U5 (74AHCT273). The latch takes over the data bus with every falling edge
// of R/W. Its outputs are valid for the whole write cycle and until the next one starts.

// The interrupt and the main loop talk to each other through two general purpose I/O
// registers. They are reached with single instructions that leave the status register
// alone, so the interrupt does not have to save it.
//   GPIOR0 bit 0 : a new byte is waiting
//   GPIOR1       : the byte
#define BYTE_WAITING 0x01

static uint8_t bytesCorrect = 0;
static uint8_t tempOFF = 0;


// Pin change interrupt for D8 to D13, only D13 (PB5, R/W) is enabled.
// It fires on both edges of R/W. With R/W low there is nothing to do yet. With R/W high
// the write cycle is over and the latch holds its byte.
//
// The numbers are the I/O addresses of the ATmega48/88/168/328:
//   0x03 PINB   0x09 PIND   0x1B PCIFR   0x1E GPIOR0   0x2A GPIOR1
//
// PIND is read before R/W is tested. A low pulse of R/W is at least half a microsecond
// long, so with R/W high at the test the byte read just before belongs to a finished
// write cycle. Clearing PCIF0 afterwards removes the request of the rising edge in case
// this run was started by the falling edge and came late; otherwise the same byte would
// be delivered twice. None of the instructions changes the status register.
ISR (PCINT0_vect, ISR_NAKED)
{
  __asm__ __volatile__ (
    "push r24        \n"
    "in   r24, 0x09  \n"   // PIND: the latched byte
    "sbis 0x03, 5    \n"   // PINB bit 5: R/W high?
    "rjmp 1f         \n"   // no, the write cycle is still running
    "sbi  0x1B, 0    \n"   // PCIFR: clear PCIF0
    "out  0x2A, r24  \n"   // GPIOR1: the byte
    "sbi  0x1E, 0    \n"   // GPIOR0: a byte is waiting
    "1:              \n"
    "pop  r24        \n"
    "reti            \n"
  );
}


// fetch the waiting byte. The interrupt is locked out for three instructions so that
// the flag and the byte always belong together.
static inline uint8_t takeByte(){
  uint8_t b;
  cli();
  GPIOR0 &= ~BYTE_WAITING;
  b = GPIOR1;
  sei();
  return b;
}


void pciSetup(byte pin)
{
    *digitalPinToPCMSK(pin) |= bit (digitalPinToPCMSKbit(pin));  // enable pin
    PCIFR  = bit (digitalPinToPCICRbit(pin)); // clear any outstanding interrupt
    PCICR  |= bit (digitalPinToPCICRbit(pin)); // enable interrupt for the group
}


void cleareeprom(){
  for (int i = 0 ; i < EEPROM.length() ; i++) {
    EEPROM.write(i, 0);
  }
}


void resetdrive(){

  digitalWrite(resetPin, LOW);
  pinMode(resetPin, OUTPUT);
  _delay_ms(50);
  digitalWrite(resetPin, HIGH);
  pinMode(resetPin, INPUT);

}


void switchrom(int8_t romnumber){

  // No bus sniffing while the ROM is switched. Nothing interrupts the delays below,
  // so the times are exact.
  uint8_t pcicr = PCICR;
  PCICR = 0;

  // blink romnumber of times
  for (int8_t x = 0; x <= romnumber; x++){
    digitalWrite (ledPin, LOW);
    _delay_ms(30);
    digitalWrite (ledPin, HIGH);
    _delay_ms(250);
  }
  _delay_ms(200);

  // 0@RNROM: keep the ROM, switch the command off until the next power-on
  if ((romnumber == -1) && (tempOFF == 0)){
    tempOFF = 1;
    romnumber = EEPROM.read(0);
  }

  // roll over to zero if rom number is too high
  if (romnumber >= romCount){
    romnumber = 0;
  }

  // switch eprompin A16 (D8/PB0)
  if (romnumber & B01){
    digitalWrite(8 , HIGH);
  }
  else {
    digitalWrite(8 , LOW);
  }

  // switch eprompin A17 (D9/PB1)
  if (romnumber & B10){
    digitalWrite(9 , HIGH);
  }
  else {
    digitalWrite(9 , LOW);
  }

  // switch eprompin A18 (D10/PB2)
  if (romnumber & B100){
    digitalWrite(10 , HIGH);
  }
  else {
    digitalWrite(10 , LOW);
  }

  uint8_t savedROM = EEPROM.read(0);
  if (savedROM != (uint8_t)romnumber){
    EEPROM.write(0, romnumber);
  }
  resetdrive();

  // start with a clean slate: no old byte, no old edge, no half command
  bytesCorrect = 0;
  GPIOR0 &= ~BYTE_WAITING;
  PCIFR = bit (PCIF0);
  PCICR = pcicr;
}


void setup() {

  // The timer interrupt of the Arduino core is not needed. All delays are counted
  // loops (_delay_ms).
  TIMSK0 = 0;

  // set data pins as inputs
  DDRD = B00000000;

  pinMode(8, OUTPUT); // eprom A16
  pinMode(9, OUTPUT); // eprom A17
  pinMode(10, OUTPUT); // eprom A18

  pinMode(rwPin, INPUT); // R/!W
  pinMode(resetPin, INPUT); // Keep reset pin as input while not performing reset.

  pinMode (ledPin, OUTPUT);

  pinMode(rstRomPin, INPUT_PULLUP); // Reset ROM button
  pinMode(selRomPin, INPUT_PULLUP); // Select ROM button

  // retrieve last used ROM from ATmega EEPROM and switch ROM using A16-A18
  uint8_t lastROM = EEPROM.read(0);
  if (lastROM >= romCount){
    cleareeprom();
    lastROM = 0;
  }
  switchrom(lastROM);

  // enable pin change interrupt on pin D13(PB5) connected to R/W on 6502
  pciSetup(rwPin);
}


void loop() {
  // own endless loop: saves the detour through the Arduino core after every pass
  for (;;) {
    if (GPIOR0 & BYTE_WAITING){
      uint8_t byteCurr = takeByte();

      // we don't have full search string yet. check if current byte is what we are looking for
      if (byteCurr == searchString[bytesCorrect]){
        // It is the byte we're waiting for. increase byte counter
        bytesCorrect++;
        if (bytesCorrect == commandLength){
          // we have our full search string. wait for next byte
          while(!(GPIOR0 & BYTE_WAITING)){}
          byteCurr = takeByte();
          // This byte should be the ROM number
          // valid numbers are 0-8 (ASCII 48-56)
          if ((byteCurr >= 48)&&(byteCurr<=56)&&(tempOFF==0)){
            // rom number within valid range. Switch rom
            switchrom(byteCurr-49);
            bytesCorrect = 0;
          }
          else if(byteCurr == searchString[0]){
            // it was the first byte in string, starting with new string
            bytesCorrect = 1;
          }
          else{
            bytesCorrect = 0;
          }
        }
      }
      // byte isn't what we are looking for, is it the first byte in the string then?
      else if(byteCurr == searchString[0]){
        // it was the first byte in string, starting with new string
        bytesCorrect = 1;
      }
      else {
        // command byte not correct at all. Start over from the beginning
        bytesCorrect = 0;
      }
    }
    else {
      // no byte waiting, do non-command related things
      uint8_t switchPins = PINC;
      if(!(switchPins & B00010000)){
        //RSTROM (PC4) LOW
        switchrom(0);
      }
      else if(!(switchPins & B00100000)){
        //SELROM (PC5) LOW
        uint8_t lastROM = EEPROM.read(0);
        lastROM++;
        // roll-over if romCount reached
        if (lastROM >= romCount){
          lastROM = 0;
        }
        switchrom(lastROM);
      }
    }
  }
}
