# VentanaSmart — ESP32 Smart Curtain Controller 🪟⚙️

Sistema domótico para la automatización de cortinas y persianas enrollables basado en **ESP32**. Permite operar la cortina en **Modo Manual** (botonera física) o **Modo Automático** (control climático y lumínico mediante sensores ambientales), incorporando retroalimentación de posición por encoder rotativo, topes de carrera por software, interfaz gráfica local en pantalla TFT/IPS y un chasis diseñado a medida para impresión 3D.

---

## 📁 Estructura del Repositorio

```text
esp32-smart-curtain-controller/
├── cad/                               # Archivos .stl / .step de engranajes, carrete y carcasa
├── docs/
│   ├── diagrama_bloques.png           # Arquitectura funcional y etapas de potencia
│   └── esquematico_conexiones.png     # Diagrama de cableado del prototipo final
├── firmware/
│   └── smart_curtain.ino              # Código fuente principal para ESP32 (Arduino C++)
├── images/                            # Renders 3D, planos acotados y fotos del prototipo
└── README.md