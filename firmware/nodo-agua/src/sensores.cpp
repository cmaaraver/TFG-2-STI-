// Lectura de sensores del nodo: ADS1115 (pH, nivel, batería), SEN0681 por RS485 y presencia de agua.
#include "sensores.h"
#include "config.h"
#include <Wire.h>
#include <Adafruit_ADS1X15.h>
#include <ModbusMaster.h>
#include <Preferences.h>
#include "i2c_compartido.h"

#ifndef AGUA_ACTIVO_ALTO
// SEN0204: salida en alto = VCC y en bajo = 0 V (wiki DFRobot SEN0204); llega a PIN_AGUA por un divisor 10k/20k.
// La wiki no dice qué nivel significa "hay agua". TODO VERIFICAR: acercar agua a la pared con el monitor
// serie abierto (agua=1 tiene que ser "hay agua"); si sale al revés, poner esto a 0.
#define AGUA_ACTIVO_ALTO 1
#endif

static Adafruit_ADS1115 ads;
static ModbusMaster mb;
static bool adsOk = false;
static volatile uint32_t pulsosCaudal = 0;
static void IRAM_ATTR contarPulso() { pulsosCaudal++; }

// ---------- Calibración guardada en la flash (NVS) ----------
// Valores por defecto = los de la librería DFRobot_PH (pH V2).
struct Calibracion {
  float ph7_mv = 1500.0f;
  float ph4_mv = 2032.44f;
  float nivel_cero_mm = NIVEL_CERO_MM;   // cero del nivel (comando "nivel0"); por defecto el de config.h
};
static Calibracion cal;

static void cargarCalibracion() {
  Preferences p;
  p.begin("cal", true);
  cal.ph7_mv = p.getFloat("ph7", cal.ph7_mv);
  cal.ph4_mv = p.getFloat("ph4", cal.ph4_mv);
  cal.nivel_cero_mm = p.getFloat("nivel0", cal.nivel_cero_mm);
  p.end();
}

static void guardarCalibracion() {
  Preferences p;
  p.begin("cal", false);
  p.putFloat("ph7", cal.ph7_mv);
  p.putFloat("ph4", cal.ph4_mv);
  p.putFloat("nivel0", cal.nivel_cero_mm);
  p.end();
}

// ---------- RS485 ----------
static void antesTx()   { if (RS485_DE >= 0) digitalWrite(RS485_DE, HIGH); }
static void despuesTx() { if (RS485_DE >= 0) digitalWrite(RS485_DE, LOW); }

// Lee un float de 2 registros (big-endian). La wiki del SEN0680 admite 0x03 y 0x04; aquí se usa 0x03.
__attribute__((unused)) static bool leerFloatModbus(uint16_t reg, float& salida) {
  uint8_t r = mb.readHoldingRegisters(reg, 2);
  if (r != mb.ku8MBSuccess) return false;
  uint32_t crudo = ((uint32_t)mb.getResponseBuffer(0) << 16) | mb.getResponseBuffer(1);
  memcpy(&salida, &crudo, sizeof(float));
  return !isnan(salida);
}

// ---------- Utilidades ----------
static float mediana(float* v, int n) {
  for (int i = 1; i < n; i++) {           // ordenación por inserción (n es pequeño)
    float x = v[i]; int j = i - 1;
    while (j >= 0 && v[j] > x) { v[j + 1] = v[j]; j--; }
    v[j + 1] = x;
  }
  return (n % 2) ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0f;
}

#ifdef SIN_ADS1115
// Montaje simple: tensión en mV leída con el ADC del ESP32 (mediana de N_MUESTRAS).
// analogReadMilliVolts usa la calibración de fábrica del chip (eFuse). Atenuación de 11 dB (por defecto):
// rango útil hasta unos 3,1 V. La calibración del pH con los tampones corrige el error que quede.
static float leerMv(uint8_t canal) {
  int pin = (canal == CANAL_PH) ? PIN_PH : (canal == CANAL_NIVEL) ? PIN_NIVEL : -1;
  if (pin < 0) return NAN;                // la batería no se mide en este montaje
  float v[N_MUESTRAS];
  for (int i = 0; i < N_MUESTRAS; i++) {
    v[i] = analogReadMilliVolts(pin);
    delay(20);
  }
  return mediana(v, N_MUESTRAS);
}
#else
// Tensión en mV de un canal del ADS1115 (mediana de N_MUESTRAS)
static float leerMv(uint8_t canal) {
  if (!adsOk) return NAN;
  float v[N_MUESTRAS];
  for (int i = 0; i < N_MUESTRAS; i++) {
    i2cTomar();                           // el bus I2C se comparte con la pantalla
    v[i] = ads.computeVolts(ads.readADC_SingleEnded(canal)) * 1000.0f;
    i2cSoltar();
    delay(20);
  }
  return mediana(v, N_MUESTRAS);
}
#endif

// ---------- Conversiones ----------
// pH por dos puntos (tampones 7 y 4) con corrección de la pendiente de Nernst por temperatura
static float calcularPH(float mv, float tempC) {
  float pendiente = 3.0f / (cal.ph4_mv - cal.ph7_mv);          // pH por mV a 25 °C
  float factorT = 298.15f / (tempC + 273.15f);
  return 7.0f - (mv - cal.ph7_mv) * pendiente * factorT;
}

// Nivel: convertidor 4-20 mA → tensión en una resistencia. Sin restar el cero (sirve para calibrarlo).
static float nivelSinCero(float mv) {
  float mA = mv / NIVEL_R_SHUNT_OHM;
  if (mA < 3.5f) return NAN;                                   // cable cortado o sensor apagado
  return (mA - 4.0f) / 16.0f * NIVEL_RANGO_MM;
}

static float calcularNivel(float mv) {
  float mm = nivelSinCero(mv);
  if (isnan(mm)) return NAN;
  mm -= cal.nivel_cero_mm;
  return mm < 0 ? 0 : mm;
}

// ---------- API ----------
void sensoresIniciar() {
  if (PIN_EN_12V >= 0) pinMode(PIN_EN_12V, OUTPUT);           // -1 = no hay conmutador (montaje simple)
  if (PIN_EN_5V >= 0)  pinMode(PIN_EN_5V, OUTPUT);
  sensoresApagar();
  pinMode(PIN_AGUA, INPUT);
#if HAY_CAUDALIMETRO
  pinMode(PIN_CAUDAL, INPUT);
#endif
  if (RS485_DE >= 0) { pinMode(RS485_DE, OUTPUT); digitalWrite(RS485_DE, LOW); }

  i2cIniciarMutex();
  Wire.begin(I2C_SDA, I2C_SCL);
#ifdef SIN_ADS1115
  adsOk = true;                                                // no hay ADS1115: se usa el ADC del ESP32
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_PH, ADC_11db);
  // Nivel con atenuación de 2,5 dB (rango útil 100-1250 mV según la documentación del ADC del ESP32 en ESP-IDF,
  // https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32/api-reference/peripherals/adc.html).
  // En el bidón de 25 L (unos 40 cm) la señal solo va de 480 a ~635 mV, así que con 11 dB se desperdiciaba casi
  // todo el rango. Con 2,5 dB cada paso del ADC vale menos mV y la lectura es más fina. Límite: por encima de
  // 1250 mV (≈ 2 m de agua) la lectura se satura, cosa que en el bidón no puede pasar.
  analogSetPinAttenuation(PIN_NIVEL, ADC_2_5db);
#else
  adsOk = ads.begin(ADS_DIRECCION, &Wire);
  if (adsOk) ads.setGain(GAIN_ONE);                            // ±4,096 V
#endif

  Serial2.begin(MODBUS_BAUDIOS, SERIAL_8N1, RS485_RX, RS485_TX);
  mb.begin(MODBUS_DIRECCION, Serial2);
  mb.preTransmission(antesTx);
  mb.postTransmission(despuesTx);

  cargarCalibracion();
}

void sensoresEncender() {
  if (PIN_EN_12V >= 0) digitalWrite(PIN_EN_12V, HIGH);
  if (PIN_EN_5V >= 0)  digitalWrite(PIN_EN_5V, HIGH);
}

void sensoresApagar() {
  if (PIN_EN_12V >= 0) digitalWrite(PIN_EN_12V, LOW);
  if (PIN_EN_5V >= 0)  digitalWrite(PIN_EN_5V, LOW);
}

float medirCaudal(uint32_t duracionMs) {
  pulsosCaudal = 0;
  attachInterrupt(digitalPinToInterrupt(PIN_CAUDAL), contarPulso, FALLING);
  delay(duracionMs);
  detachInterrupt(digitalPinToInterrupt(PIN_CAUDAL));
  float hz = pulsosCaudal * 1000.0f / duracionMs;
  return hz / CAUDAL_HZ_POR_LMIN;
}

Medida sensoresMedir() {
  Medida m;
  m.fallo_ads = !adsOk;

  // 1) Oxígeno y temperatura (SEN0681)
#if MODBUS_REGISTROS_OK
  float o2, t;
  bool okO2 = leerFloatModbus(REG_OXIGENO_MGL, o2);
  bool okT  = leerFloatModbus(REG_TEMPERATURA_C, t);
  if (okO2) m.oxigeno_mgl = o2;
  if (okT)  m.temperatura_c = t;
  m.fallo_rs485 = !(okO2 && okT);
#else
  m.fallo_rs485 = true;                                        // registros sin configurar todavía
#endif

  float tComp = isnan(m.temperatura_c) ? TEMP_DEFECTO_C : m.temperatura_c;
  m.temp_defecto = isnan(m.temperatura_c);

  // 2) Analógicos
  float mvPH = leerMv(CANAL_PH);
  float mvNivel = leerMv(CANAL_NIVEL);
  float mvBat = leerMv(CANAL_BATERIA);

  if (!isnan(mvPH))    m.ph = calcularPH(mvPH, tComp);
  if (!isnan(mvNivel)) m.nivel_mm = calcularNivel(mvNivel);
  if (!isnan(mvBat))   m.bateria_mv = mvBat * DIVISOR_BATERIA;

  // 3) Presencia de agua (nivel mínimo del depósito)
  m.agua_presente = (digitalRead(PIN_AGUA) == (AGUA_ACTIVO_ALTO ? HIGH : LOW));

  if (m.ph < 0 || m.ph > 14) m.ph = NAN;                       // lectura imposible = sin dato
  return m;
}

// ---------- Modo calibración (monitor serie a 115200) ----------
// Lee la salinidad del SEN0681. La wiki no dice si es un entero o un float, así que se enseñan las dos lecturas.
static void leerSalinidad() {
  uint8_t r = mb.readHoldingRegisters(REG_SALINIDAD, 2);
  if (r != mb.ku8MBSuccess) { Serial.printf("Salinidad: sin respuesta (error Modbus 0x%02X)\n", r); return; }
  uint16_t a = mb.getResponseBuffer(0), b = mb.getResponseBuffer(1);
  uint32_t crudo = ((uint32_t)a << 16) | b;
  float f; memcpy(&f, &crudo, sizeof(float));
  Serial.printf("Salinidad: registros 0x%04X 0x%04X  (como entero: %u, como float: %.3f)\n", a, b, a, f);
}

// Escribe un registro del SEN0681 con la función 0x06 y cuenta si ha ido bien
static void escribirRegistro(uint16_t reg, uint16_t valor, const char* que) {
  uint8_t r = mb.writeSingleRegister(reg, valor);
  if (r == mb.ku8MBSuccess) Serial.printf("%s: OK\n", que);
  else Serial.printf("%s: ERROR Modbus 0x%02X\n", que, r);
}
// Lee y enseña los registros 0x0000-0x0005 del SEN0681 tal cual llegan y como float (saturación, O2, temperatura).
// Sirve para comprobar con el sensor real que el mapa es el de la wiki del SEN0680 (TODO VERIFICAR de config.h).
static void leerRegistrosO2() {
  uint8_t r = mb.readHoldingRegisters(REG_SATURACION, 6);
  if (r != mb.ku8MBSuccess) {
    Serial.printf("SEN0681: sin respuesta (error Modbus 0x%02X). E2 = no contesta nadie: revisar cableado, A/B y 12 V\n", r);
    return;
  }
  const char* nombres[3] = {"saturacion (1 = 100 %)", "O2 mg/L", "temperatura C"};
  for (int i = 0; i < 3; i++) {
    uint16_t a = mb.getResponseBuffer(2 * i), b = mb.getResponseBuffer(2 * i + 1);
    uint32_t crudo = ((uint32_t)a << 16) | b;
    float f; memcpy(&f, &crudo, sizeof(float));
    Serial.printf("  0x%04X: 0x%04X 0x%04X  -> %.3f  %s\n", REG_SATURACION + 2 * i, a, b, f, nombres[i]);
  }
}

// Prueba la dirección MODBUS_DIRECCION a 2400, 4800, 9600 y 19200 baudios por si el sensor no viene a 4800.
// Al acabar deja otra vez MODBUS_BAUDIOS. Si contesta a otra velocidad, se cambia MODBUS_BAUDIOS en config.h.
static void buscarSensor() {
  const uint32_t velocidades[] = {2400, 4800, 9600, 19200};
  for (uint32_t v : velocidades) {
    Serial2.end();
    Serial2.begin(v, SERIAL_8N1, RS485_RX, RS485_TX);
    mb.begin(MODBUS_DIRECCION, Serial2);
    uint8_t r = mb.readHoldingRegisters(REG_OXIGENO_MGL, 2);
    Serial.printf("  %5u baudios, direccion %d: %s\n", (unsigned)v, MODBUS_DIRECCION,
                  r == mb.ku8MBSuccess ? "CONTESTA" : "nada");
  }
  Serial2.end();
  Serial2.begin(MODBUS_BAUDIOS, SERIAL_8N1, RS485_RX, RS485_TX);
  mb.begin(MODBUS_DIRECCION, Serial2);
}

static void imprimir(const Medida& m) {
  Serial.printf("T=%.2f C  O2=%.2f mg/L  pH=%.2f  nivel=%.0f mm  bat=%.0f mV  agua=%d  rs485_err=%d\n",
                m.temperatura_c, m.oxigeno_mgl, m.ph, m.nivel_mm, m.bateria_mv,
                m.agua_presente, m.fallo_rs485);
}

void modoCalibracion() {
  Serial.println("\n=== MODO CALIBRACION ===");
#if HAY_CAUDALIMETRO
  Serial.println("Comandos: leer | mv | o2 | buscar | caudal | ph7 | ph4 | nivel0 | sal | sal0 | o2_100 | o2_cero | ver | reset | salir");
#else
  Serial.println("Comandos: leer | mv | o2 | buscar | ph7 | ph4 | nivel0 | sal | sal0 | o2_100 | o2_cero | ver | reset | salir");
#endif
  sensoresEncender();
  Serial.println("Esperando calentamiento de sensores (60 s)...");
  delay(T_CALENTAMIENTO_MS);

  while (true) {
    if (!Serial.available()) { delay(50); continue; }
    String c = Serial.readStringUntil('\n');
    c.trim();
    Medida m = sensoresMedir();

    if (c == "leer") {
      imprimir(m);
#if HAY_CAUDALIMETRO
    } else if (c == "caudal") {                  // con la bomba (que va aparte) encendida
      Serial.printf("Caudal: %.2f L/min\n", medirCaudal(T_MEDIDA_CAUDAL_MS));
#endif
    } else if (c == "ph7") {
      cal.ph7_mv = leerMv(CANAL_PH); guardarCalibracion();
      Serial.printf("pH7 guardado: %.1f mV\n", cal.ph7_mv);
    } else if (c == "ph4") {
      cal.ph4_mv = leerMv(CANAL_PH); guardarCalibracion();
      Serial.printf("pH4 guardado: %.1f mV\n", cal.ph4_mv);
    } else if (c == "mv") {                      // tensiones crudas en los pines, para comprobar el cableado
      float mvPH = leerMv(CANAL_PH), mvN = leerMv(CANAL_NIVEL);
      Serial.printf("pH: %.0f mV   nivel: %.0f mV (%.2f mA, %.0f mm sin restar el cero)   agua: pin=%d\n",
                    mvPH, mvN, mvN / NIVEL_R_SHUNT_OHM, nivelSinCero(mvN), digitalRead(PIN_AGUA));
    } else if (c == "nivel0") {                  // con la sonda de nivel en el fondo del bidón VACÍO
      float mm = nivelSinCero(leerMv(CANAL_NIVEL));
      if (isnan(mm)) { Serial.println("Nivel sin señal (menos de 3,5 mA): revisar el KIT0139"); }
      else { cal.nivel_cero_mm = mm; guardarCalibracion(); Serial.printf("Cero del nivel guardado: %.0f mm\n", mm); }
    } else if (c == "o2") {                      // registros crudos del SEN0681 (comprobar el mapa)
      leerRegistrosO2();
    } else if (c == "buscar") {                  // ¿a qué velocidad contesta el SEN0681?
      buscarSensor();
    } else if (c == "sal") {
      leerSalinidad();
    } else if (c == "sal0") {                    // agua de red (dulce): salinidad a 0
      escribirRegistro(REG_SALINIDAD, 0, "Salinidad a 0");
      leerSalinidad();
    } else if (c == "o2_100") {                  // SEN0681 en aire saturado de agua (wiki SEN0680)
      escribirRegistro(REG_CALIBRACION, 2, "Calibracion O2 al 100 %");
    } else if (c == "o2_cero") {                 // SEN0681 en solución sin oxígeno (sulfito sódico)
      escribirRegistro(REG_CALIBRACION, 1, "Calibracion O2 a cero");
    } else if (c == "ver") {
      Serial.printf("ph7=%.1f mV  ph4=%.1f mV  nivel0=%.0f mm\n", cal.ph7_mv, cal.ph4_mv, cal.nivel_cero_mm);
    } else if (c == "reset") {
      cal = Calibracion(); guardarCalibracion(); Serial.println("Calibracion por defecto");
    } else if (c == "salir") {
      sensoresApagar(); Serial.println("Quitar el puente MODO_CAL y reiniciar"); return;
    } else {
      Serial.println("Comando no valido");
    }
  }
}
