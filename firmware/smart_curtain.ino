#include <Arduino.h>
#include "BluetoothSerial.h"
#include "DHT.h"
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include <SPI.h>

// Verificar soporte Bluetooth en el core ESP32
#if !defined(CONFIG_BT_ENABLED) || !defined(CONFIG_BLUEDROID_ENABLED)
#error Bluetooth no esta habilitado en la configuracion de la placa ESP32
#endif

BluetoothSerial SerialBT;

// ===============================
// --- CONFIGURACIÓN DE SENSORES ---
// ===============================
#define LUZ_PIN 4      // Sensor de luz TEMT6000 (ADC 3.3V)
#define DHT_PIN 15     // Sensor temperatura/humedad DHT11
#define DHTTYPE DHT11
DHT dht(DHT_PIN, DHTTYPE);

// ===============================
// --- CONFIGURACIÓN DE BOTONES Y PUENTE H (L298N) ---
// ===============================
#define BTN_MENOS 33   // Pulsador físico: Bajar / Cerrar cortina
#define BTN_MAS   25   // Pulsador físico: Subir / Abrir cortina

// Nota: Si conectas el motor JGY-370 al Canal B del L298N (como en el esquemático),
// intercambia estos pines por los de IN3, IN4 y ENB según tu cableado.
#define IN1 14
#define IN2 12
#define ENA 32         // Salida PWM velocidad motor

// ===============================
// --- CONFIGURACIÓN DE ENCODER Y TRANSMISIÓN ---
// ===============================
#define ENCODER_CLK 19
#define ENCODER_DT  35 // Input-only en ESP32 (sin pull-up interno)
#define ENCODER_SW  34 // Input-only en ESP32 (requiere resistencia pull-up externa 10k a 3.3V)

volatile long encoderCount = 0;
volatile int lastCLKState = LOW;

// Parámetros mecánicos reales (CAD VentanaSmart)
const float DIENTES_MOTOR   = 20.0; // Engranaje eje motor (Ø 32.98 mm)
const float DIENTES_ENCODER = 11.0; // Engranaje encoder (Ø 20.39 mm)
const float PULSOS_ENCODER  = 20.0; // Pulsos por vuelta del encoder rotativo
const float PULSOS_POR_VUELTA_CARRETE = PULSOS_ENCODER * (DIENTES_MOTOR / DIENTES_ENCODER); // ~36.36 pulsos/vuelta

// Límites de carrera por software (carrete Ø interno 31.85 mm -> ~100 mm de cuerda por vuelta)
// Calibrar MAX_POS según la altura de tu ventana (ej. 10 vueltas = ~364 pulsos)
const long MIN_POS = 0;     // Cortina totalmente cerrada (0%)
const long MAX_POS = 364;   // Cortina totalmente abierta (100%)

// ===============================
// --- UMBRALES MODO AUTOMÁTICO (CON HISTÉRESIS) ---
// ===============================
const float TEMP_CERRAR_ALTA = 28.0;  // °C: cierra para bloquear ganancia térmica solar
const float TEMP_ABRIR_BAJA  = 25.0;  // °C: permite apertura cuando refresca
const float LUX_ABRIR_DIA    = 300.0; // lx: iluminación diurna suficiente para abrir
const float LUX_CERRAR_NOCHE = 100.0; // lx: oscurece, cierra por privacidad

// ===============================
// --- CONFIGURACIÓN PANTALLA IPS 0.96" ST7735 (80x160) ---
// ===============================
#define TFT_CS   16
#define TFT_DC   17
#define TFT_RST  18
#define TFT_MOSI 21
#define TFT_SCLK 22

SPIClass spiVspi(VSPI);
Adafruit_ST7735 tft = Adafruit_ST7735(&spiVspi, TFT_CS, TFT_DC, TFT_RST);

#define COLOR_DARKGREY tft.color565(60, 60, 60)

// ===============================
// --- ESTADOS Y TEMPORIZADORES NO BLOQUEANTES ---
// ===============================
enum ModoOperacion {
  MODO_MANUAL,
  MODO_AUTO
};

ModoOperacion modoActual = MODO_MANUAL;
ModoOperacion ultimoModoMostrado = MODO_AUTO; // Fuerza dibujado inicial

int comandoRemotoBT = 0; // 0 = ninguno, 1 = subir, -1 = bajar

float temperatura = 0.0;
float humedad = 0.0;
float lux = 0.0;
float vueltasCarrete = 0.0;

// Antirrebote (debounce) para botón del encoder
int ultimoEstadoSW = HIGH;
unsigned long ultimoTiempoDebounceSW = 0;
const unsigned long DEBOUNCE_DELAY = 50;

// Temporizadores con millis()
unsigned long prevMillisTFT = 0;
const unsigned long INTERVALO_TFT = 250;

unsigned long prevMillisSensores = 0;
const unsigned long INTERVALO_SENSORES = 2000; // DHT11 requiere >= 2s entre lecturas

// ===============================
// --- INTERRUPCIÓN HARDWARE DEL ENCODER ---
// ===============================
void IRAM_ATTR leerEncoder() {
  int clkState = digitalRead(ENCODER_CLK);
  int dtState = digitalRead(ENCODER_DT);

  if (clkState != lastCLKState) {
    if (dtState != clkState) {
      encoderCount++; // Subiendo / Abriendo
    } else {
      encoderCount--; // Bajando / Cerrando
    }
  }
  lastCLKState = clkState;
}

// ===============================
// --- CONTROL DE MOTOR JGY-370 CON TOPES ---
// ===============================
void moverMotor(int direccion, uint8_t velocidad, long posActual, bool &subiendo, bool &bajando) {
  // direccion: 1 = subir, -1 = bajar, 0 = detener
  if (direccion == 1 && posActual < MAX_POS) {
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, HIGH);
    analogWrite(ENA, velocidad);
    subiendo = true;
    bajando = false;
  } 
  else if (direccion == -1 && posActual > MIN_POS) {
    digitalWrite(IN1, HIGH);
    digitalWrite(IN2, LOW);
    analogWrite(ENA, velocidad);
    subiendo = false;
    bajando = true;
  } 
  else {
    // Detener motor al soltar botones o alcanzar MIN_POS / MAX_POS
    digitalWrite(IN1, LOW);
    digitalWrite(IN2, LOW);
    analogWrite(ENA, 0);
    subiendo = false;
    bajando = false;
    // Si llegó al tope, limpiar orden remota pendiente
    if ((direccion == 1 && posActual >= MAX_POS) || (direccion == -1 && posActual <= MIN_POS)) {
      comandoRemotoBT = 0;
    }
  }
}

// ===============================
// --- LECTURA DE COMANDOS BLUETOOTH ---
// ===============================
void procesarBluetooth() {
  if (!SerialBT.available()) return;

  String cmd = SerialBT.readStringUntil('\n');
  cmd.trim();
  cmd.toUpperCase();

  if (cmd == "SUBIR" || cmd == "U" || cmd == "ABRIR") {
    modoActual = MODO_MANUAL;
    comandoRemotoBT = 1;
    SerialBT.println("OK: Subiendo cortina (MANUAL)");
  } 
  else if (cmd == "BAJAR" || cmd == "D" || cmd == "CERRAR") {
    modoActual = MODO_MANUAL;
    comandoRemotoBT = -1;
    SerialBT.println("OK: Bajando cortina (MANUAL)");
  } 
  else if (cmd == "PARAR" || cmd == "P" || cmd == "STOP") {
    comandoRemotoBT = 0;
    SerialBT.println("OK: Motor detenido");
  } 
  else if (cmd == "AUTO" || cmd == "A") {
    comandoRemotoBT = 0;
    modoActual = MODO_AUTO;
    SerialBT.println("OK: Modo AUTOMATICO activado");
  } 
  else if (cmd == "MANUAL" || cmd == "M") {
    comandoRemotoBT = 0;
    modoActual = MODO_MANUAL;
    SerialBT.println("OK: Modo MANUAL activado");
  }
}

// ===============================
// --- FUNCIONES DE PANTALLA (160x80 HORIZONTAL) ---
// ===============================
void pantallaBienvenida() {
  tft.fillScreen(ST77XX_BLACK);
  for (int i = 30; i <= 255; i += 25) {
    uint16_t color = tft.color565(i, i, 255);
    tft.setTextColor(color, ST77XX_BLACK);
    tft.setTextSize(2);
    tft.setCursor(10, 22);
    tft.print("VENTANASMART");
    delay(25);
  }
  tft.setTextColor(ST77XX_YELLOW);
  tft.setTextSize(1);
  tft.setCursor(22, 50);
  tft.print("Iniciando sistema...");
  delay(900);
  tft.fillScreen(ST77XX_BLACK);
}

void dibujarInterfazBase() {
  tft.fillScreen(ST77XX_BLACK);

  // Cabecera (y: 0..13)
  tft.setTextColor(ST77XX_CYAN);
  tft.setTextSize(1);
  tft.setCursor(4, 3);
  tft.print("VENTANASMART");
  tft.drawLine(0, 13, 160, 13, ST77XX_WHITE);

  // Cuadrícula 2x2 (y: 14..61)
  tft.drawLine(80, 13, 80, 61, COLOR_DARKGREY);
  tft.drawLine(0, 37, 160, 37, COLOR_DARKGREY);

  // Pie de pantalla (y: 62..79)
  tft.drawLine(0, 61, 160, 61, ST77XX_WHITE);
  tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(4, 67);
  tft.print("Motor:");
}

void actualizarBadgeModo() {
  if (modoActual == ultimoModoMostrado) return;

  tft.fillRect(108, 1, 50, 11, ST77XX_BLACK);
  tft.setTextSize(1);
  if (modoActual == MODO_AUTO) {
    tft.fillRoundRect(110, 1, 46, 11, 2, ST77XX_GREEN);
    tft.setTextColor(ST77XX_BLACK);
    tft.setCursor(121, 3);
    tft.print("AUTO");
  } else {
    tft.fillRoundRect(110, 1, 46, 11, 2, ST77XX_ORANGE);
    tft.setTextColor(ST77XX_BLACK);
    tft.setCursor(115, 3);
    tft.print("MANUAL");
  }
  ultimoModoMostrado = modoActual;
}

void actualizarValores(float temp, float hum, float luz, long posActual) {
  actualizarBadgeModo();

  // Cuadrante 1: Temperatura (Superior Izquierdo)
  tft.fillRect(2, 16, 76, 19, ST77XX_BLACK);
  tft.setTextColor(ST77XX_RED);
  tft.setTextSize(2);
  tft.setCursor(4, 18);
  tft.print(temp, 1);
  tft.setTextSize(1);
  tft.print("C");

  // Cuadrante 2: Humedad (Superior Derecho)
  tft.fillRect(82, 16, 76, 19, ST77XX_BLACK);
  tft.setTextColor(ST77XX_BLUE);
  tft.setTextSize(2);
  tft.setCursor(86, 18);
  tft.print(hum, 0);
  tft.setTextSize(1);
  tft.print("%HR");

  // Cuadrante 3: Luz Ambiental (Inferior Izquierdo)
  tft.fillRect(2, 40, 76, 19, ST77XX_BLACK);
  tft.setTextColor(ST77XX_GREEN);
  tft.setTextSize(2);
  tft.setCursor(4, 42);
  tft.print(luz, 0);
  tft.setTextSize(1);
  tft.print("lx");

  // Cuadrante 4: Porcentaje Apertura (Inferior Derecho)
  int porcentaje = constrain(map(posActual, MIN_POS, MAX_POS, 0, 100), 0, 100);
  tft.fillRect(82, 40, 76, 19, ST77XX_BLACK);
  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(2);
  tft.setCursor(86, 42);
  tft.print(porcentaje);
  tft.setTextSize(1);
  tft.print("%");
}

void actualizarIndicadorMotor(bool subir, bool bajar, long posActual) {
  uint16_t colorUp = subir ? ST77XX_GREEN : COLOR_DARKGREY;
  uint16_t colorDown = bajar ? ST77XX_GREEN : COLOR_DARKGREY;

  // Flechas direccionales en esquina inferior derecha
  tft.fillTriangle(132, 74, 138, 65, 144, 74, colorUp);   // ↑
  tft.fillTriangle(147, 65, 153, 74, 159, 65, colorDown); // ↓

  tft.fillRect(42, 64, 86, 13, ST77XX_BLACK);
  tft.setTextSize(1);
  tft.setCursor(42, 67);
  if (subir) {
    tft.setTextColor(ST77XX_GREEN);
    tft.print("ABRIENDO");
  } else if (bajar) {
    tft.setTextColor(ST77XX_YELLOW);
    tft.print("CERRANDO");
  } else if (posActual >= MAX_POS) {
    tft.setTextColor(ST77XX_CYAN);
    tft.print("ABIERTA 100%");
  } else if (posActual <= MIN_POS) {
    tft.setTextColor(ST77XX_CYAN);
    tft.print("CERRADA 0%");
  } else {
    tft.setTextColor(ST77XX_WHITE);
    tft.print("DETENIDO");
  }
}

// ===============================
// --- SETUP ---
// ===============================
void setup() {
  Serial.begin(115200);
  SerialBT.begin("VentanaSmart_ESP32"); // Nombre Bluetooth visible desde el celular
  dht.begin();

  // Botonera y Puente H L298N
  pinMode(BTN_MENOS, INPUT_PULLUP);
  pinMode(BTN_MAS, INPUT_PULLUP);
  pinMode(IN1, OUTPUT);
  pinMode(IN2, OUTPUT);
  pinMode(ENA, OUTPUT);
  digitalWrite(IN1, LOW);
  digitalWrite(IN2, LOW);
  analogWrite(ENA, 0);

  // Encoder rotativo
  pinMode(ENCODER_CLK, INPUT);
  pinMode(ENCODER_DT, INPUT);
  pinMode(ENCODER_SW, INPUT); // Requiere resistencia pull-up externa de 10k a 3.3V en GPIO 34
  lastCLKState = digitalRead(ENCODER_CLK);
  attachInterrupt(digitalPinToInterrupt(ENCODER_CLK), leerEncoder, CHANGE);

  // Pantalla IPS 0.96" 80x160 ST7735
  spiVspi.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  // Nota: Si los colores o bordes aparecen desplazados según el lote del módulo,
  // prueba cambiar INITR_MINI160x80 por INITR_GREENTAB o INITR_BLACKTAB.
  tft.initR(INITR_MINI160x80);
  tft.setRotation(1); // 160x80 horizontal
  pantallaBienvenida();
  dibujarInterfazBase();
}

// ===============================
// --- LOOP PRINCIPAL ---
// ===============================
void loop() {
  unsigned long currentMillis = millis();

  // 1. Lectura atómica de posición del encoder y conversión a vueltas de carrete
  noInterrupts();
  long posActual = encoderCount;
  interrupts();
  vueltasCarrete = posActual / PULSOS_POR_VUELTA_CARRETE;

  // 2. Comandos Bluetooth desde dispositivo móvil
  procesarBluetooth();

  // 3. Conmutación Manual <-> Automático con botón del encoder (ENCODER_SW)
  int lecturaSW = digitalRead(ENCODER_SW);
  if (lecturaSW != ultimoEstadoSW) {
    ultimoTiempoDebounceSW = currentMillis;
  }
  if ((currentMillis - ultimoTiempoDebounceSW) > DEBOUNCE_DELAY) {
    static int estadoConfirmadoSW = HIGH;
    if (lecturaSW != estadoConfirmadoSW) {
      estadoConfirmadoSW = lecturaSW;
      if (estadoConfirmadoSW == LOW) {
        comandoRemotoBT = 0;
        modoActual = (modoActual == MODO_MANUAL) ? MODO_AUTO : MODO_MANUAL;
        Serial.printf("Modo cambiado a: %s\n", modoActual == MODO_AUTO ? "AUTOMATICO" : "MANUAL");
      }
    }
  }
  ultimoEstadoSW = lecturaSW;

  // 4. Lectura periódica de sensores (cada 2000 ms sin bloquear)
  if (currentMillis - prevMillisSensores >= INTERVALO_SENSORES) {
    prevMillisSensores = currentMillis;

    int valorADC = analogRead(LUZ_PIN);
    float voltaje = valorADC * (3.3 / 4095.0);
    lux = voltaje * 500.0;

    float nuevaHum = dht.readHumidity();
    float nuevaTemp = dht.readTemperature();
    if (!isnan(nuevaHum) && !isnan(nuevaTemp)) {
      humedad = nuevaHum;
      temperatura = nuevaTemp;
    }
  }

  // 5. Lógica de control de movimiento
  int estadoMenos = digitalRead(BTN_MENOS);
  int estadoMas   = digitalRead(BTN_MAS);
  bool subir = false;
  bool bajar = false;
  int direccionDeseada = 0;

  // Prioridad de seguridad: cualquier pulsación física anula Bluetooth y pasa a MANUAL
  if (estadoMas == LOW || estadoMenos == LOW) {
    comandoRemotoBT = 0;
    if (modoActual == MODO_AUTO) {
      modoActual = MODO_MANUAL;
    }
  }

  if (modoActual == MODO_MANUAL) {
    if (estadoMas == LOW && estadoMenos == HIGH) {
      direccionDeseada = 1;  // Subir manual con botón físico
    } else if (estadoMenos == LOW && estadoMas == HIGH) {
      direccionDeseada = -1; // Bajar manual con botón físico
    } else if (comandoRemotoBT != 0) {
      direccionDeseada = comandoRemotoBT; // Movimiento ordenado por Bluetooth
    } else {
      direccionDeseada = 0;
    }
  } 
  else { // MODO_AUTO
    // Prioridad 1: Protección térmica (cerrar si supera 28 °C)
    if (temperatura >= TEMP_CERRAR_ALTA && posActual > MIN_POS) {
      direccionDeseada = -1;
    }
    // Prioridad 2: Control lumínico cuando la temperatura es confortable (<= 25 °C)
    else if (temperatura <= TEMP_ABRIR_BAJA) {
      if (lux >= LUX_ABRIR_DIA && posActual < MAX_POS) {
        direccionDeseada = 1;  // Abrir de día
      } else if (lux <= LUX_CERRAR_NOCHE && posActual > MIN_POS) {
        direccionDeseada = -1; // Cerrar de noche
      }
    }
  }

  // Accionar motor JGY-370 respetando topes de carrera
  moverMotor(direccionDeseada, 200, posActual, subir, bajar);

  // 6. Actualización de pantalla TFT y telemetría Serial cada 250 ms
  if (currentMillis - prevMillisTFT >= INTERVALO_TFT) {
    prevMillisTFT = currentMillis;
    actualizarValores(temperatura, humedad, lux, posActual);
    actualizarIndicadorMotor(subir, bajar, posActual);

    Serial.printf("[%s] Pos:%ld (%.2f vueltas) | T:%.1fC | H:%.0f%% | Lux:%.0flx\n",
                  modoActual == MODO_AUTO ? "AUTO" : "MANUAL",
                  posActual, vueltasCarrete, temperatura, humedad, lux);
  }
}