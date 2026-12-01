# SecureLock — OSHA 1910.147 Multi-Factor LOTO Interlock

[![Compliance](https://img.shields.io/badge/Safety_Standard-OSHA_1910.147-red.svg)](https://www.osha.gov/laws-regs/regulations/standardnumber/1910/1910.147)
[![Hardware](https://img.shields.io/badge/Microcontroller-Renesas_RA6E2-0052cc.svg)](https://www.renesas.com/)
[![SCADA](https://img.shields.io/badge/Supervisory_Control-Python_SCADA_Terminal-00f0ff.svg)](https://flask.palletsprojects.com/)
[![License](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)

> **An Intelligent Cyber-Physical Multi-Factor Lockout/Tagout (LOTO) Interlock System engineered for heavy industrial machinery safety, zero-kinetic state verification, and anti-tamper compliance.**

---

## 📌 Executive Summary

Traditional industrial safety in manufacturing plants relies heavily on **1950s-era mechanical padlocks and paper tags** for Lockout/Tagout (LOTO). Despite strict regulations, unexpected machine startup and residual kinetic energy remain leading causes of catastrophic workplace amputations and fatalities.

**SecureLock** modernizes industrial safety into an Industry 4.0 compliant, automated cyber-physical system. Powered by a **Renesas RA6E2 32-bit ARM Cortex-M33** edge microcontroller and an **Aero-Quantum SCADA Terminal**, SecureLock enforces a deterministic 3-tier authentication protocol before physically releasing the mechanical solenoid guard.

---

## 🔒 3-Gate Security Architecture

```mermaid
flowchart TD
    A["Operator Approaches Locked Machine"] --> B["GATE 1: Identity Verification<br>(13.56 MHz RFID Keycard)"]
    B -- "5s Scan Window" --> C{"Valid Credential?"}
    C -- "No" --> A
    C -- "Yes" --> D["GATE 2: Dynamic Intent Challenge<br>(Ephemeral Word: ALPHA / BRAVO / CHARLIE / DELTA)"]
    D --> E{"2-Axis Joystick Vector Match?"}
    E -- "Wrong Move / Timeout" --> F["🚨 GATE 4: SECURITY LOCKOUT<br>(30s Penalty + Air-Raid Siren)"]
    F --> D
    E -- "Correct Vector" --> G["GATE 3: Zero-Kinetic Machine Interlock<br>(KY-031 Piezo Kinetic Sensor)"]
    G --> H{"Machine Vibrating / Inertia?"}
    H -- "Kinetic Motion Detected" --> I["⛔ Access Denied: Red Waveform<br>Solenoid Remains Locked"]
    I --> G
    H -- "Zero Energy State Verified" --> J["🔓 UNLOCKED: Solenoid Released (+3.3V)<br>Machine Hatch Safe to Open"]
```

---

## 🚀 Key Advancements Over Industry Standards

| Feature | Standard Factory Padlocks | Commercial RFID Switches | **SecureLock (This Project)** |
| :--- | :---: | :---: | :---: |
| **OSHA 1910.147 Compliance** | Manual Dependent | Partial | **Automated Cyber-Physical** |
| **Authentication Factors** | 1 (Physical Key) | 1 (Badge ID) | **3 (RFID + Vector + Kinetic)** |
| **Stolen Badge Protection** | None | None | **Dynamic Rolling Challenge** |
| **Residual Inertia Guard** | Manual Visual Check | Blind PLC Timer | **Active Vibration Sensor Interlock** |
| **Tamper & Brute-Force Penalty** | None | Error LED | **30s Lockout + Acoustic Turbine Siren** |
| **Real-Time SCADA Telemetry** | Paper Logbook | Closed Bus | **Live Waveform & Web SCADA Node** |

---

## 🛠️ Hardware Bill of Materials (BOM)

| Component | Function / Specification | Interface to MCU |
| :--- | :--- | :--- |
| **Renesas RA6E2 (FPB-RA6E2)** | 32-bit ARM Cortex-M33 Core @ 200 MHz, Edge Deterministic FSM | Core Board |
| **RFID Reader (RC522)** | 13.56 MHz Mifare Tag Credential Verification | SPI / UART |
| **2-Axis Industrial Joystick** | Ephemeral Vector Token Authorization (Up/Down/Left/Right) | Analog ADC (P000, P001) |
| **KY-031 Kinetic Sensor** | Machine Residual Vibration & Flywheel Inertia Detection | Digital GPIO / IRQ |
| **Electromagnetic Solenoid** | Physical Mechanical Locking Bolt (+3.3V / Relay Active HIGH) | Digital Output (P105) |
| **USB-UART Bridge** | Bidirectional Telemetry & SCADA Command Link | COM Port @ 115200 Baud |

---

## 📁 Repository Structure

```
SecureLock_OSHA1910_Interlock/
├── firmware/
│   └── hal_entry.c                # Renesas RA6E2 Embedded C FSM & Sensor Drivers
├── scada/
│   ├── web_dashboard.py           # Python Flask SCADA Terminal, Web Audio Siren & Remote
│   └── START_SECURELOCK.bat       # 1-Click Desktop Startup Launcher
├── requirements.txt               # Python Dependencies
├── .gitignore                     # Git Exclusion Rules
└── README.md                      # Technical Documentation
```

---

## 💻 Quickstart Guide

### 1. Embedded Firmware (Renesas e² studio)
1. Open **e² studio** and import the `MFA_Vault` project.
2. Build project (`Ctrl + B`).
3. Connect the Renesas RA6E2 via USB and flash the target firmware.

### 2. SCADA Supervisory Terminal (Python)
1. Install Python 3.10+ dependencies:
   ```bash
   pip install -r requirements.txt
   ```
2. Start the SCADA dashboard:
   ```bash
   python scada/web_dashboard.py
   ```
   *(Or double-click `scada/START_SECURELOCK.bat` on Windows)*

3. Access the interfaces:
   * **Laptop Supervisory Console:** `http://localhost:5000`
   * **Mobile Operator Remote:** `http://<YOUR_LOCAL_IP>:5000/remote` (or `http://<HOSTNAME>.local:5000/remote`)

---

## 📜 Industrial Standards Reference
* **US Department of Labor / OSHA:** [29 CFR 1910.147 — The Control of Hazardous Energy (Lockout/Tagout)](https://www.osha.gov/laws-regs/regulations/standardnumber/1910/1910.147)
* **ISO Standard:** ISO 14118 (Safety of machinery — Prevention of unexpected start-up)
* **Functional Safety:** ISO 13849-1 / IEC 62061

---

## 👥 Authors & Academic Credits
* **Project Name:** SecureLock LOTO Multi-Factor Interlock
* **Hardware Platform:** Renesas RA6E2 (Renesas Electronics)
* **Author:** M.Akshaya Sivagami
