#include "HW_Config.h"

#ifdef BME680_INSTALLED
#include <Wire.h>
#include <SPI.h>
#include <Adafruit_Sensor.h>
#include "Adafruit_BME680.h"
#endif

#ifdef BME680_INSTALLED
//#define BME68X_DEFAULT_ADDRESS (0x76)    ///< The default I2C address to be modified 
//in Adafruit_BME680.h from 0x77 to 0x76
Adafruit_BME680 bme_680;  // I2C
bool bme680_sensor_status = true;
#endif
#ifdef WATCHDOG_ENABLE
Watchdog watchdog;
#endif
// Variables and constants used in calculating the windspeed.
volatile unsigned long timeSinceLastTick = 0;
volatile unsigned long lastTick = 0;
volatile unsigned long updateCounter = 0;

volatile unsigned long timeSinceLastBeat = 0;
volatile unsigned long lastBeatMillis = 0;


// Variables to manage the blinking
unsigned long previousBlinkMillis = 0;  // stores the last time the LED was updated
const long blink_interval = 1000;         // interval at which to blink (milliseconds)

static uint32_t rainfallCounts = 0;
static uint32_t lastRainfallMillis = 0;
static unsigned long rainHourlyTimer = 0;//25/9/2025
String windDirection = "";
float windSpeed = 0.0;
static int  avgADC = 0;
static int A1_mV = 0;

struct WIMWV_Payload_S WindSpdAngledata = {0.0, 0};
struct WIMWA_Payload_S WeatherAnalyticsdata = {0.0};
struct WIMDT_Payload_S DeviceTelemetrydata = {0};

struct WIMWV_Payload_S *WindSpdAngle = &WindSpdAngledata;
struct WIMWA_Payload_S *WeatherAnalytics = &WeatherAnalyticsdata;
struct WIMDT_Payload_S *DeviceTelemetry = &DeviceTelemetrydata;

#ifdef POWER_MGMNT_ENABLED
static bool RPiPowerState = true; //default ON
static bool safeUpperVbatDetected = false;
static bool safeLowerVbatDetected = false;
unsigned long lastBatVoltSafeUpperDetectMillis = 0;
unsigned long lastBatVoltSafeLowerDetectMillis = 0;
unsigned long currentMillis = 0;
unsigned long CountDownMillis = 0;
En_ShutdownSeqReq shutdownSeqReq = EN_INIT_SHUTDOWN_SEQ_NA;
#endif

#ifdef RESET_RAIN_GAUGE
int SerialRxFlag = 0;

void IRAM_ATTR serialISR() {
  SerialRxFlag = 1;
}
#endif //RESET_RAIN_GAUGE

int getBatteryVolt(void);
void PayloadTransmitOverSerial(int);
int PayloadChecksumCalculate(String);
void turnOffRelay(void);
void turnOnRelay(void);
void setLedOn(unsigned long duration);
void setLedOff(void);
void heartBeatRxHandler(void);
String getWindDirectionFromWindAngle(int WindAngle);
float getWindAngle(void); 
void uvLightOn(void);
void uvLightOff(void);

#ifdef POWER_MGMNT_ENABLED
void HandlePowerManagement(void);
#endif

void setup() {
  delay(5);  // Delay to get startup
  Serial.begin(115200);
  

  pinMode(RELAY_PIN_A_RPI_POWER, OUTPUT);
  pinMode(RELAY_PIN_B_RPI_POWER, OUTPUT);
  pinMode(STATUS_LED_PIN,OUTPUT);

  //UV Light
  pinMode(UV_LIGHT_EN, OUTPUT);
  digitalWrite(UV_LIGHT_EN, LOW);

  
  //Heartbeat pin; Rpi sends 0.5 Hz square wave when alive
  pinMode(HEARTBEAT_PIN,INPUT);
#ifdef POWER_MGMNT_ENABLED
  attachInterrupt(digitalPinToInterrupt(HEARTBEAT_PIN), heartBeatRxHandler, RISING);
#endif
  // Indicate we are starting over by holding led off
	setLedOff();
  
#ifdef BME680_INSTALLED
  Wire.begin();
#endif //BME680_INSTALLED
#ifdef WEATHERSENSOR_INSTALLED
  // Wind speed sensor setup. The windspeed is calculated according to the number
  //  of ticks per second. Timestamps are captured in the interrupt, and then converted
  //  into mph.
  pinMode(WIND_SPD_PIN, INPUT);  // Wind speed sensor
  attachInterrupt(digitalPinToInterrupt(WIND_SPD_PIN), windTick, RISING);

  // Rain sesnor setup. Rainfall is tracked by ticks per second, and timestamps of
  //  ticks are tracked so rainfall can be "aged" (i.e., rain per hour, per day, etc)
  pinMode(RAIN_PIN, INPUT);  // Rain sensor
  attachInterrupt(digitalPinToInterrupt(RAIN_PIN), rainTick, RISING);
#endif // WEATHERSENSOR_INSTALLED
#ifdef BME680_INSTALLED
  if (!bme_680.begin()) {
    Serial.println(F("Could not find a valid BME680 sensor, check wiring!"));
    bme680_sensor_status = false;
  }

  if (bme680_sensor_status == true) {
    // Set up oversampling and filter initialization
    bme_680.setTemperatureOversampling(BME680_OS_8X);
    bme_680.setHumidityOversampling(BME680_OS_2X);
    bme_680.setPressureOversampling(BME680_OS_4X);
    bme_680.setIIRFilterSize(BME680_FILTER_SIZE_3);
    bme_680.setGasHeater(320, 150);  // 320*C for 150 ms
  }
#endif  //BME680_INSTALLED

  turnOnRelay();
#ifdef WATCHDOG_ENABLE
  // Indicate we are in setup by holding LED on
	if (!watchdog.tripped())
	{
		// blink once to indicate power cycle reset
		setLedOn((unsigned long)SETUP_LED_ON_IF_NOT_TRIPPED_DURATION);
	}
	else
	{
		// blink twice to indicate watchdog tripped reset
		setLedOn((unsigned long)SETUP_LED_ON_IF_TRIPPED_DURATION);
		setLedOff();
		setLedOn((unsigned long)SETUP_LED_ON_IF_TRIPPED_DURATION);
	}

  // Setup watchdog
  watchdog.enable(Watchdog::TIMEOUT_4S);
#else
  setLedOn((unsigned long)SETUP_LED_ON_DURATION);
  setLedOff();
  setLedOn((unsigned long)SETUP_LED_ON_DURATION);
  setLedOff();
#endif

  lastRainfallMillis = millis();
#ifdef RESET_RAIN_GAUGE
  Serial.setRxFIFOFull(1);  // Trigger ISR when at least one byte is received
  Serial.onReceive(serialISR);
#endif //RESET_RAIN_GAUGE
}

void loop() {

  blinkStatusLED();
  static unsigned long nmeaUpdateTimer = 0;  
  static unsigned long rainHourlyTimer = 0;  // Hourly rain gauge timer
  DeviceTelemetry->batmV = getBatteryVolt();
  //readBatteryVoltage();
#ifdef ENABLE_SERIAL_DEBUG
  Serial.print(F("Bat Voltage = "));      
  Serial.print(DeviceTelemetry->batmV);
  Serial.println(F(" mV"));
#endif // ENABLE_SERIAL_DEBUG
#ifdef WEATHERSENSOR_INSTALLED
  // Windspeed calculation, in mph. timeSinceLastTick gets updated by an
  //  interrupt when ticks come in from the wind speed sensor.
  if (timeSinceLastTick != 0) {
    windSpeed = 1000.0 / timeSinceLastTick;
  }

  if((millis() - lastTick) > 3000)
  {
    windSpeed = 0;
  }

  //1 m/h = 0.0002777778 m/s
  //Update NMEA data for wind speed in mps
  WindSpdAngle->windSpeed = windSpeed * MPH_WIND_SPEED_REQUIRED_TO_CLOSE_SWITCH_ONCE_PER_SECOND * MPH_TO_MPS;

  // Calculate the wind direction and display it as a string.
  //int windAngle = getWindAngle();
  // Update NMEA Struct data for Wind Direction
  WindSpdAngle->windAngle = getWindAngle();
  WindSpdAngle->windDir = getWindDirectionFromWindAngle((int)WindSpdAngle->windAngle);
  // Update NMEA Struct data for Rain Guage till date
  WeatherAnalytics->rainGuage_RainFall = float(rainfallCounts) * RAINFALL_PER_TIPPING_MM; 
#ifdef ENABLE_SERIAL_DEBUG
  Serial.print(F("WindSpeed = "));      
  Serial.print(WindSpdAngle->windSpeed);
  Serial.println(F(" mps"));

  Serial.print(F("WindDirection = "));      
  Serial.print(WindSpdAngle->windAngle);
  Serial.println(F(" deg"));

  Serial.print(F("RainFall = "));      
  Serial.print(WeatherAnalytics->rainGuage_RainFall);
  Serial.println(F(" mm"));
#endif //ENABLE_SERIAL_DEBUG
#endif //WEATHERSENSOR_INSTALLED

#ifdef BME680_INSTALLED
    if (bme680_sensor_status == true) {
      unsigned long endTime = bme_680.beginReading();
      if (endTime == 0) {
#ifdef ENABLE_SERIAL_DEBUG
        Serial.println(F("Failed to begin reading :("));
#endif //ENABLE_SERIAL_DEBUG
        return;
      }
#ifdef ENABLE_SERIAL_DEBUG
      Serial.print(F("Reading started at "));
      Serial.print(millis());
      Serial.print(F(" and will finish at "));
      Serial.println(endTime);

      Serial.println(F("You can do other work during BME680 measurement."));
      delay(50);  // This represents parallel work.
      // There's no need to delay() until millis() >= endTime: bme_680.endReading()
      // takes care of that. It's okay for parallel work to take longer than
      // BME680's measurement time.
#endif //ENABLE_SERIAL_DEBUG
      // Obtain measurement results from BME680. Note that this operation isn't
      // instantaneous even if milli() >= endTime due to I2C/SPI latency.
      if (!bme_680.endReading()) {
#ifdef ENABLE_SERIAL_DEBUG
        Serial.println(F("Failed to complete reading :("));
#endif //ENABLE_SERIAL_DEBUG
        return;
      }
      WeatherAnalytics->bme680_Temperature = bme_680.temperature;
      WeatherAnalytics->bme680_Pressure = bme_680.pressure / 100.0;
      WeatherAnalytics->bme680_Humidity = bme_680.humidity;
      WeatherAnalytics->bme680_Altitude = bme_680.readAltitude(SEALEVELPRESSURE_HPA);

#ifdef ENABLE_SERIAL_DEBUG
      Serial.print(F("Reading completed at "));
      Serial.println(millis());

      Serial.print(F("Temperature = "));      
      Serial.print(WeatherAnalytics->bme680_Temperature);
      Serial.println(F(" *C"));

      Serial.print(F("Pressure = "));
      Serial.print(WeatherAnalytics->bme680_Pressure);
      Serial.println(F(" hPa"));

      Serial.print(F("Humidity = "));
      Serial.print(WeatherAnalytics->bme680_Humidity);
      Serial.println(F(" %"));

      Serial.print(F("Gas = "));
      Serial.print(bme_680.gas_resistance / 1000.0);
      Serial.println(F(" KOhms"));

      Serial.print(F("Approx. Altitude = "));
      Serial.print(WeatherAnalytics->bme680_Altitude);
      Serial.println(F(" m"));
#endif //ENABLE_SERIAL_DEBUG
    }
#endif  //BME680_INSTALLED

  // Update NMEA data once every NMEA_UPDATE_INTERVAL.
  if (millis() - nmeaUpdateTimer >= NMEA_UPDATE_INTERVAL) {

    nmeaUpdateTimer = millis();
    // Set up the generic use-every-time part of the URL
  #ifdef WEATHERSENSOR_INSTALLED
    PayloadTransmitOverSerial(1);

    delay(100);
  #endif //WEATHERSENSOR_INSTALLED

   // PayloadTransmitOverSerial(2);

    #ifdef RESET_RAIN_GAUGE_HOURLY
    if (millis() - rainHourlyTimer >= RAIN_GAUGE_HOURLY_RESET_INTERVAL) {
        rainHourlyTimer = millis();
        Serial.println(F("Resetting rain gauge after 1 hour."));
        rainfallCounts = 0; 
    }
   #endif
    PayloadTransmitOverSerial(2);
    delay(100);

    PayloadTransmitOverSerial(3);

    updateCounter++;
  }

#ifdef POWER_MGMNT_ENABLED
  HandlePowerManagement();
#endif
#ifdef WATCHDOG_ENABLE
  watchdog.reset();
#endif
#ifdef RESET_RAIN_GAUGE
if (SerialRxFlag == 1) {
    if (Serial.available()) 
    {
      SerialRxFlag = 0;
      String incomingChar = Serial.readStringUntil('\r');
      incomingChar.trim();
      if (incomingChar.equals(RAINGAUGE_RESET_CMD)) {
        rainfallCounts = 0;
      }
      else if (incomingChar.equals(UV_LIGHT_ON)) {
        uvLightOn();
      }
      else if (incomingChar.equals(UV_LIGHT_OFF)) {
        uvLightOff();
      }
      
    }
  }
#endif //RESET_RAIN_GAUGE
}

// Keep track of when the last tick came in on the wind sensor.
void windTick(void) {
  timeSinceLastTick = millis() - lastTick;
  lastTick = millis();
}

void rainTick(void) {
  if((millis() - lastRainfallMillis) < MIN_MILLIS_PER_RAINFALL)
  {
    // There's not been enough time since the last interrupt, so this is
    // likely just the switch bouncing
    return;
  }
  // Enough time has passed that this is probably a real signal instead of a
  // bounce, so update the time of the last interrupt to be now
  lastRainfallMillis = millis();
  // Increment counter
  rainfallCounts++;

}


// For the purposes of this calculation, 0deg is when the wind vane
//  is pointed at the anemometer. The angle increases in a clockwise
//  manner from there.
float getWindAngle(void) {

  int windDirSensorVal = 0;
  String windAngle = "";

  for(int i = 0; i<20; i++)
  {
    windDirSensorVal += analogReadMilliVolts(WIND_DIR_PIN);
    delay(5);
  }
  windDirSensorVal = windDirSensorVal / 20;

  if (windDirSensorVal > 3050) {
#ifdef ENABLE_SERIAL_DEBUG
    Serial.println("ERROR: Wind Sensor Open Circuit");
#endif
    windAngle = "0";
  } else {
    if (windDirSensorVal < 310) windAngle = "90";         //E
    else if (windDirSensorVal < 610) windAngle = "135";   //SE
    else if (windDirSensorVal < 1000) windAngle = "180";  //S
    else if (windDirSensorVal < 1500) windAngle = "45";   //NE
    else if (windDirSensorVal < 2100) windAngle = "225";  //SW
    else if (windDirSensorVal < 2600) windAngle = "0";    //N
    else if (windDirSensorVal < 2750) windAngle = "315";  //NW
    else if (windDirSensorVal < 2910) windAngle = "270";  //W
    else windAngle = "0";
  }

  return windAngle.toFloat();

}

String getWindDirectionFromWindAngle(int WindAngle)
{
  switch(WindAngle)
  {
    case 0:
    windDirection = "N";
    break;

    case 45:
    windDirection = "NE";
    break;

    case 90:
    windDirection = "E";
    break;

    case 135:
    windDirection = "SE";
    break;

    case 180:
    windDirection = "S";
    break;

    case 225:
    windDirection = "SW";
    break;

    case 270:
    windDirection = "W";
    break;

    case 315:
    windDirection = "NW";
    break;

    default:
    windDirection = "NA";
  }

  return windDirection;
}


//Calculate the checksum of data, byte by byte using XOR operation
//before calculation, exclude "$" and "*" from the string
int PayloadChecksumCalculate(String payloadToChecksum)
{
  int checksum = 0x00;
  //fetch data which is between "$" and "*" as a substring from payload data
  String StrToChecksumCal = payloadToChecksum.substring(payloadToChecksum.indexOf(PAYLOAD_BEGIN) + 1, payloadToChecksum.indexOf(PAYLOAD_ASTERISK));
  //get the length of the payload data excluding "$" and "*"
  int len = StrToChecksumCal.length();
  //assign substring as a c string to a char pointer
  const char* StrByteArray = StrToChecksumCal.c_str();
  //find checksum of substing, each byte by byte XOR op
  for(int i = 0; i < len; i++)
  {
    checksum ^= StrByteArray[i];

  }
  //return calculated checksum
  return checksum;
}

//Transmit payload data over Serial Comm port including checksum at the end
void PayloadTransmitOverSerial(int type)
{
  String payloadData = "";
  switch(type)
  {
    case 1: //WIMWV: $WIMWV,112.5,T,0.000561,M,A*13
    payloadData = "";
    payloadData += PAYLOAD_BEGIN;
    payloadData += "WIMWV";
    payloadData += COMMA_SEPARATOR;
    payloadData += String(WindSpdAngle->windAngle, 1);
    payloadData += COMMA_SEPARATOR;
    payloadData += THEORETICAL; //RELATIVE;
    payloadData += COMMA_SEPARATOR;
    payloadData += String(WindSpdAngle->windSpeed, 6);
    payloadData += COMMA_SEPARATOR;
    payloadData += WIND_SPEED_MPS; //WIND_SPEED_KNOTS; //WIND_SPEED_KMPH; //WIND_SPEED_STATUTE_MILESPHOuR
    payloadData += COMMA_SEPARATOR;
    payloadData += DATA_VALID; //DATA_INVALID
    payloadData += PAYLOAD_ASTERISK;
    payloadData += String(PayloadChecksumCalculate(payloadData), HEX);
    payloadData += PAYLOAD_END;

    Serial.print(payloadData);
    break;

    case 2: //WIMWA: $WIMWA,12.123,mm*5d / $WIMWA,0.000,mm,30.6,C,946.8,hPa,66.9,%,568.8,m*35
    payloadData = "";
    payloadData += PAYLOAD_BEGIN;
    payloadData += "WIMWA";
    payloadData += COMMA_SEPARATOR;
    payloadData += String(WeatherAnalytics->rainGuage_RainFall, 3);
    payloadData += COMMA_SEPARATOR;
    payloadData += RAIN_GUAGE_UNITS;
  #ifdef BME680_INSTALLED
    payloadData += COMMA_SEPARATOR;
    payloadData += String(WeatherAnalytics->bme680_Temperature, 1);
    payloadData += COMMA_SEPARATOR;
    payloadData += TEMPERATURE_DEG_C;
    payloadData += COMMA_SEPARATOR;
    payloadData += String(WeatherAnalytics->bme680_Pressure, 1);
    payloadData += COMMA_SEPARATOR;
    payloadData += PRESSURE_HECTO_PASCAL;
    payloadData += COMMA_SEPARATOR;
    payloadData += String(WeatherAnalytics->bme680_Humidity, 1);
    payloadData += COMMA_SEPARATOR;
    payloadData += HUMIDITY_PERCENT;
    payloadData += COMMA_SEPARATOR;
    payloadData += String(WeatherAnalytics->bme680_Altitude, 1);
    payloadData += COMMA_SEPARATOR;
    payloadData += ALTITUDE_UNITS;
  #endif //BME680_INSTALLED
    payloadData += PAYLOAD_ASTERISK;
    payloadData += String(PayloadChecksumCalculate(payloadData), HEX);
    payloadData += PAYLOAD_END;    

    Serial.print(payloadData);
    break;

    case 3:
    payloadData = "";
    payloadData += PAYLOAD_BEGIN;
    payloadData += "WIMDT";
    payloadData += COMMA_SEPARATOR;
    payloadData += PROG_VER;
    payloadData += COMMA_SEPARATOR;
    payloadData += String(DeviceTelemetry->batmV);
    payloadData += COMMA_SEPARATOR;
    payloadData += MILLI_VOLTAGE_UNITS;
    payloadData += COMMA_SEPARATOR;
    payloadData += String(updateCounter);
#ifdef POWER_MGMNT_ENABLED
    payloadData += COMMA_SEPARATOR;
    payloadData += String(shutdownSeqReq);
    payloadData += COMMA_SEPARATOR;
    payloadData += String(HEARTBEAT_RX_TIMEOUT);
#endif
    payloadData += PAYLOAD_ASTERISK;
    payloadData += String(PayloadChecksumCalculate(payloadData), HEX);
    payloadData += PAYLOAD_END;    

    Serial.print(payloadData);

    break;


    default:
    //nothing
    break;
  }
}

int getBatteryVolt(void)
{
  float adc_val_mv = 0.0;
  for(int i = 0; i < SAMPLES; i++) {
    adc_val_mv += analogReadMilliVolts(BATTERY_PIN_IN);
  }
  adc_val_mv = adc_val_mv/SAMPLES;
  float batteryVoltageMv = adc_val_mv * (R1 + R2) / R2;

#ifdef ENABLE_SERIAL_DEBUG
    Serial.print("adc_val_mv: ");
    Serial.print(adc_val_mv);
    Serial.print(" | batteryVoltageMv: ");
    Serial.println(batteryVoltageMv);
#endif

  return ((int)batteryVoltageMv + BAT_VOLT_OFFSET + DIODE_VOLT_DROP);
}

void turnOnRelay(void)
{
  digitalWrite(RELAY_PIN_A_RPI_POWER, HIGH); 
  delay(2); //2ms pulse signal 
  digitalWrite(RELAY_PIN_A_RPI_POWER, LOW);
}

void turnOffRelay(void)
{
  digitalWrite(RELAY_PIN_B_RPI_POWER, HIGH);
  delay(2);//2ms pulse signal 
  digitalWrite(RELAY_PIN_B_RPI_POWER, LOW);
}

void setLedOff()
{
  digitalWrite(STATUS_LED_PIN,LOW);
  delay(SETUP_LED_OFF_DURATION);
}

void setLedOn(unsigned long duration)
{
  digitalWrite(STATUS_LED_PIN,HIGH);
	delay(duration);
}

/******************************************************************** UV-LIGHT FUNCTIONS ********************************************************/ 

void uvLightOn()
{
  if(DeviceTelemetry->batmV >= SAFE_BAT_VOLTAGE_LOWER_THRESHOLD)
  {
    digitalWrite(UV_LIGHT_EN, HIGH);
  }
  else
  {
    digitalWrite(UV_LIGHT_EN, LOW);
  }
  
}

void uvLightOff()
{
  digitalWrite(UV_LIGHT_EN, LOW);
}

/******************************************************************** UV-LIGHT FUNCTIONS End ********************************************************/ 


#ifdef POWER_MGMNT_ENABLED
void HandlePowerManagement(void)
{
  currentMillis = millis();

  //Check if heartbeat received in HEARTBEAT_RX_TIMEOUT milliseconds
  if((currentMillis-lastBeatMillis) > HEARTBEAT_RX_TIMEOUT)
  {
    //Do not check heartbeat until RPi boots up
    if(currentMillis > RPI_BOOTUP_TIMEOUT)
    {
#ifdef ENABLE_SERIAL_DEBUG_PM
      Serial.print(RPiPowerState);
      Serial.print(" :No Heartbeat: ");
      Serial.print(DeviceTelemetry->batmV);
      Serial.print(" [");
      Serial.print(avgADC);
      Serial.println("]");
#endif
      avgADC = 0;
    }

    if(shutdownSeqReq == EN_INIT_SHUTDOWN_SEQ_BAT_LOW)
    {
      static uint8_t i = 60;
      if((millis() - CountDownMillis) > 1000)
      {
        CountDownMillis = millis();
#ifdef ENABLE_SERIAL_DEBUG_PM
        Serial.print("Turning OFF pi in: ");
        Serial.print(i);
        Serial.println(" Seconds");
#endif
        i--;
        if(i == 0)
        {
          turnOffRelay();
          RPiPowerState = false;
          shutdownSeqReq = EN_INIT_SHUTDOWN_SEQ_NA;
        }
      }
    }
  }

  // Rpi is powered down and battery is above SAFE_BAT_VOLTAGE_UPPER_THRESHOLD, turn ON Rpi
  if((RPiPowerState == false) && (DeviceTelemetry->batmV >= SAFE_BAT_VOLTAGE_UPPER_THRESHOLD))
  {
    //Serial.println(">=13V");
    if(safeUpperVbatDetected == false)
    {
      lastBatVoltSafeUpperDetectMillis = currentMillis;
      safeUpperVbatDetected = true;
    }
    if ((currentMillis - lastBatVoltSafeUpperDetectMillis) >= BAT_VOLTAGE_SAFE_CHECK_TIMEOUT)
    {
#ifdef ENABLE_SERIAL_DEBUG_PM
      Serial.print("Battery Voltage is above safe upper threshold for ");
      Serial.print(BAT_VOLTAGE_SAFE_CHECK_TIMEOUT);
      Serial.print(" , ");
      Serial.print(DeviceTelemetry->batmV);
      Serial.println("\nPowering ON Pi");
#endif
      turnOnRelay();
      RPiPowerState = true;
    }
  }
  else
  {
    //Serial.println("<13V");
    //VBAT is below safe upper threshold, reset the timer
    lastBatVoltSafeUpperDetectMillis = currentMillis;
    safeUpperVbatDetected = false;
  }

  // Rpi is powered ON and battery is below SAFE_BAT_VOLTAGE_LOWER_THRESHOLD, turn OFF Rpi
  if((RPiPowerState == true) && (DeviceTelemetry->batmV <= SAFE_BAT_VOLTAGE_LOWER_THRESHOLD))
  {
    //Serial.println("<12V");
    if(safeLowerVbatDetected == false)
    {
      lastBatVoltSafeLowerDetectMillis = currentMillis;
      safeLowerVbatDetected = true;
    }
    if ((currentMillis - lastBatVoltSafeLowerDetectMillis) >= BAT_VOLTAGE_SAFE_CHECK_TIMEOUT)
    {
      if(shutdownSeqReq != EN_INIT_SHUTDOWN_SEQ_BAT_LOW )
      {
#ifdef ENABLE_SERIAL_DEBUG_PM
        Serial.print("Battery Voltage is at lower safe threshold for :");
        Serial.print(BAT_VOLTAGE_SAFE_CHECK_TIMEOUT);
        Serial.print(" , ");
        Serial.print(DeviceTelemetry->batmV);
        Serial.println(" Powering OFF Pi");
#endif
      }
      uvLightOff();
      turnOffRelay();
      //RPiPowerState = false;
      shutdownSeqReq = EN_INIT_SHUTDOWN_SEQ_BAT_LOW;
    }
  }
  else
  {
    //Serial.println(">12V");
    //VBAT is above lower safe, reset the timer
    lastBatVoltSafeLowerDetectMillis = currentMillis;
    safeLowerVbatDetected = false;
  }
}
#endif

void heartBeatRxHandler(void)
{
#ifdef ENABLE_SERIAL_DEBUG
  Serial.print("Beat: ");
  Serial.println(DeviceTelemetry->batmV);
#endif
  //timeSinceLastBeat = millis() - lastBeatMillis;
  lastBeatMillis = millis();
}

// Function to blink the LED without using delay()
void blinkStatusLED() {
  // Get the current time in milliseconds
  unsigned long currentMillis = millis();

  // Check if it's time to toggle the LED (i.e., if enough time has passed)
  if (currentMillis - previousBlinkMillis >= blink_interval) {
    // Save the last time the LED was updated
    previousBlinkMillis = currentMillis;

    // Toggle the LED state
    digitalWrite(STATUS_LED_PIN, !digitalRead(STATUS_LED_PIN));
  }
}
