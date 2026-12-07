# ESP32 Smart Curtain Controller

Sistema electromecánico y domótico para la automatización de cortinas y persianas enrollables basado en **ESP32 (C++)**. Integra control en lazo cerrado mediante encoder rotativo, modos de operación manual/automático por variables ambientales, interfaz gráfica local en pantalla TFT/IPS, conectividad Bluetooth y transmisión mecánica diseñada a medida en CAD para impresión 3D[cite: 20, 21, 22].

![Prototipo ensamblado](images/prototipo_final.jpg)
*Prototipo funcional montado: chasis impreso en 3D, tren de engranajes, carrete, pantalla TFT/IPS y etapa de control[cite: 21, 22].*

---

## Características Principales

* **Control de Posición en Lazo Cerrado:** Lectura de pulsos mediante **encoder rotativo** para rastrear apertura porcentual ($0\% - 100\%$) y establecer **topes de carrera por software**, evitando sobrecargas mecánicas al llegar a los extremos.
* **Modos de Operación:**
  * **Automático (Climático y Lumínico):** Apertura y cierre autónomo según umbrales de luminosidad, temperatura y humedad ambiental[cite: 20, 21].
  * **Manual y Remoto:** Control mediante botonera física local con interfaz visual en pantalla **TFT/IPS**, monitoreo vía **Bluetooth** y soporte para comandos de voz[cite: 20, 21].
* **Diseño Mecánico Custom (`cad/`):** Carcasa, carrete y sistema de engranajes reductores modelados en CAD (`.step` / `.stl`) para transmisión de torque con bajo perfil.

---

## Arquitectura del Sistema y Electrónica

El diseño separa la lógica de control en **3,3 V** (ESP32, sensores y pantalla) de la **etapa de potencia** del actuador para evitar caídas de tensión y ruido electromagnético durante el arranque del motor[cite: 21, 22].

![Diagrama de bloques](docs/diagrama_bloques.png)

### Lista de Materiales (Hardware)
* **Microcontrolador:** ESP32 DevKit (dual-core, Wi-Fi/Bluetooth integrado)
* **Actuación y Potencia:** Motorreductor DC + driver puente H *(indicar modelo, ej. L298N / TB6612FNG)* y fuente externa
* **Sensores:** Encoder rotativo incremental, sensor de luminosidad (LDR/BH1750) y sensor de temperatura/humedad (DHT22/BME280)
* **Interfaz Hombre-Máquina (HMI):** Pantalla TFT/IPS a color + botonera física de control local[cite: 21]

### Esquemático de Conexiones

![Esquemático de conexiones](docs/esquematico_conexiones.png)

---

## Diseño Mecánico (CAD)

![Render 3D y despiece](images/render_3d.png)

Los archivos fuente y listos para manufactura aditiva se encuentran en `cad/`:
* **Engranajes y carrete:** Reducción mecánica acoplada al eje del motorreductor y el encoder.
* **Carcasa:** Alojamiento con ventilación, montaje para pantalla TFT/IPS, acceso a botonera y fijación a muro/marco[cite: 21, 22].

---

## Estructura del Repositorio

```text
├── firmware/
│   └── smart_curtain.ino         # Máquina de estados, lectura de encoder, sensores y HMI
├── cad/                          # Archivos .step y .stl (carcasa, engranajes y carrete)
├── docs/
│   ├── diagrama_bloques.png      # Arquitectura funcional y etapas de potencia
│   └── esquematico_conexiones.png # Diagrama eléctrico de cableado
└── images/                       # Renders 3D, planos acotados y fotografías del prototipo[cite: 22]
```

## Compilación y Carga

1. Abrir `firmware/smart_curtain.ino` en **Arduino IDE** o **PlatformIO**[cite: 22].
2. Instalar las librerías de pantalla (`TFT_eSPI` / `Adafruit_GFX`) y sensores correspondientes según la configuración de pines al inicio del código.
3. Seleccionar placa **ESP32 Dev Module** y cargar el firmware.