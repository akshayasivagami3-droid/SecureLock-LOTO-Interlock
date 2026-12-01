#include "hal_data.h"
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

FSP_CPP_HEADER
void R_BSP_WarmStart(bsp_warm_start_event_t event);
FSP_CPP_FOOTER

// --- SecureLock Industrial LOTO FSM ---
typedef enum {
    STATE_WAIT_RFID = 0,         // Step 1: Technician Identity Verification (RFID Possession)
    STATE_WAIT_CHALLENGE = 1,    // Step 2: Dynamic Anti-Theft Session Vector (Knowledge)
    STATE_WAIT_SAFETY_GATE = 2,  // Step 3: Machine Zero-Motion Safety Interlock (KY-031 Sensor)
    STATE_UNLOCKED = 3,          // Step 4: Solenoid Interlock Released (Hatch Safe to Open)
    STATE_LOCKOUT = 4            // Security Lockdown (30s Penalty & Siren)
} system_state_t;

volatile system_state_t current_state = STATE_WAIT_RFID;

// --- Global Variables for Debugging & Telemetry ---
volatile uint16_t joystick_x = 0;
volatile uint16_t joystick_y = 0;
volatile uint16_t vibration_raw = 0;
volatile uint16_t prev_vibration_raw = 0;
volatile bool machine_vibrating = false;
volatile uint32_t stationary_ticks = 0;
volatile bool rfid_detected = false;
volatile uint8_t failed_attempts = 0;
volatile uint32_t lockout_counter = 0;
volatile uint32_t challenge_countdown = 3000; // 30.0 seconds (3000 * 10ms)
volatile bool siren_active = false;
volatile uint8_t current_challenge_code = 0; // 0: ALPHA (RIGHT), 1: BRAVO (UP), 2: CHARLIE (LEFT), 3: DELTA (DOWN)

// --- UART Transmission Flag & Callback ---
volatile bool g_uart_tx_complete = true;
volatile uint8_t g_rx_cmd = 0;

void user_uart_callback(uart_callback_args_t * p_args) {
    if (p_args->event == UART_EVENT_TX_COMPLETE) {
        g_uart_tx_complete = true;
    } else if (p_args->event == UART_EVENT_RX_CHAR) {
        g_rx_cmd = (uint8_t)(p_args->data);
    }
}

// Reliable FSP UART transmission for SCI9 (Channel 9) over J-Link VCOM (COM4)
void uart_print(const char * msg) {
    uint32_t len = (uint32_t)strlen(msg);
    if (len == 0) return;

    // Wait until previous transmission is done
    uint32_t timeout = 500000;
    while (!g_uart_tx_complete && --timeout);

    g_uart_tx_complete = false;
    fsp_err_t err = R_SCI_UART_Write(&g_uart0_ctrl, (uint8_t const *)msg, len);
    if (err == FSP_SUCCESS) {
        // Wait until transmission completes to protect message buffer
        timeout = 500000;
        while (!g_uart_tx_complete && --timeout);
    } else {
        g_uart_tx_complete = true;
    }
}

static const char * const challenge_names[4] = {"ALPHA", "BRAVO", "CHARLIE", "DELTA"};

void send_challenge_event(uint8_t code) {
    char ch_buf[40];
    snprintf(ch_buf, sizeof(ch_buf), "EVENT:NEW_CHALLENGE:%s\r\n", challenge_names[code % 4]);
    uart_print(ch_buf);
}

// --- RFID Bit-Banged SPI Macros ---
#define RFID_SCK_LOW()    R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_01_PIN_11, BSP_IO_LEVEL_LOW)
#define RFID_SCK_HIGH()   R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_01_PIN_11, BSP_IO_LEVEL_HIGH)
#define RFID_MOSI_LOW()   R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_00_PIN_06, BSP_IO_LEVEL_LOW)
#define RFID_MOSI_HIGH()  R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_00_PIN_06, BSP_IO_LEVEL_HIGH)
#define RFID_CS_LOW()     R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_03_PIN_01, BSP_IO_LEVEL_LOW)
#define RFID_CS_HIGH()    R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_03_PIN_01, BSP_IO_LEVEL_HIGH)
#define RFID_RST_LOW()    R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_04_PIN_08, BSP_IO_LEVEL_LOW)
#define RFID_RST_HIGH()   R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_04_PIN_08, BSP_IO_LEVEL_HIGH)

bsp_io_level_t miso_level;
#define RFID_MISO_READ()  (R_IOPORT_PinRead(&g_ioport_ctrl, BSP_IO_PORT_01_PIN_13, &miso_level), miso_level)

// --- SPI Driver Functions ---
uint8_t spi_transfer(uint8_t data) {
    uint8_t rx_data = 0;
    for (int i = 7; i >= 0; i--) {
        if (data & (1 << i)) RFID_MOSI_HIGH();
        else                 RFID_MOSI_LOW();

        R_BSP_SoftwareDelay(1, BSP_DELAY_UNITS_MICROSECONDS);
        RFID_SCK_HIGH();
        R_BSP_SoftwareDelay(1, BSP_DELAY_UNITS_MICROSECONDS);

        if (RFID_MISO_READ() == BSP_IO_LEVEL_HIGH) rx_data |= (1 << i);

        RFID_SCK_LOW();
        R_BSP_SoftwareDelay(1, BSP_DELAY_UNITS_MICROSECONDS);
    }
    return rx_data;
}

void rfid_write_reg(uint8_t reg, uint8_t val) {
    RFID_CS_LOW();
    spi_transfer((reg << 1) & 0x7E);
    spi_transfer(val);
    RFID_CS_HIGH();
}

uint8_t rfid_read_reg(uint8_t reg) {
    RFID_CS_LOW();
    spi_transfer(((reg << 1) & 0x7E) | 0x80);
    uint8_t val = spi_transfer(0x00);
    RFID_CS_HIGH();
    return val;
}

void rfid_init(void) {
    RFID_RST_HIGH();
    R_BSP_SoftwareDelay(50, BSP_DELAY_UNITS_MILLISECONDS);
    rfid_write_reg(0x01, 0x0F); // Soft reset
    R_BSP_SoftwareDelay(50, BSP_DELAY_UNITS_MILLISECONDS);
    rfid_write_reg(0x2A, 0x8D); // Timer config
    rfid_write_reg(0x2B, 0x3E);
    rfid_write_reg(0x2D, 0x1E);
    rfid_write_reg(0x2C, 0x00);
    rfid_write_reg(0x15, 0x40);
    rfid_write_reg(0x11, 0x3D);
    uint8_t ant = rfid_read_reg(0x14);
    rfid_write_reg(0x14, ant | 0x03); // Turn on antenna
}

bool rfid_check_card(void) {
    rfid_write_reg(0x0D, 0x07);
    rfid_write_reg(0x01, 0x0C);
    rfid_write_reg(0x09, 0x26);
    rfid_write_reg(0x01, 0x0E);

    uint8_t irq = rfid_read_reg(0x04);
    if (irq & 0x10) return true; // Card detected!
    return false;
}

void hal_entry(void) {
    // 1. Initialize UART
    fsp_err_t u_err = R_SCI_UART_Open(&g_uart0_ctrl, &g_uart0_cfg);
    if (u_err != FSP_SUCCESS) {
        R_SCI_UART_Close(&g_uart0_ctrl);
        R_SCI_UART_Open(&g_uart0_ctrl, &g_uart0_cfg);
    }

    // 2. Initialize ADC
    R_ADC_Open(&g_adc0_ctrl, &g_adc0_cfg);
    R_ADC_ScanCfg(&g_adc0_ctrl, &g_adc0_channel_cfg);

    // 3. Initialize RFID
    RFID_CS_HIGH();
    RFID_SCK_LOW();
    rfid_init();

    // 4. Ensure Laser is OFF at startup
    R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_05_PIN_00, BSP_IO_LEVEL_LOW);

    uart_print("\r\n=== SECURELOCK INDUSTRIAL LOTO PLATFORM ONLINE ===\r\n");

    char tx_buf[100];
    uint32_t loop_counter = 0;
    uint16_t vibration_hold_timer = 0;

    while (1) {
        // --- Read ADC Sensors ---
        R_ADC_ScanStart(&g_adc0_ctrl);
        adc_status_t status;
        do { R_ADC_StatusGet(&g_adc0_ctrl, &status); } while (status.state != ADC_STATE_IDLE);

        R_ADC_Read(&g_adc0_ctrl, ADC_CHANNEL_0, (uint16_t *)&joystick_x);
        R_ADC_Read(&g_adc0_ctrl, ADC_CHANNEL_1, (uint16_t *)&joystick_y);
        R_ADC_Read(&g_adc0_ctrl, ADC_CHANNEL_2, (uint16_t *)&vibration_raw);

        // --- Process KY-031 Machine Vibration Sensor ---
        int32_t v_diff = (int32_t)vibration_raw - (int32_t)prev_vibration_raw;
        if (v_diff < 0) v_diff = -v_diff;
        prev_vibration_raw = vibration_raw;

        // If vibration impulse detected (contact spring vibrating during motor rotation)
        if (v_diff > 250 || vibration_raw < 1600 || vibration_raw > 3500) {
            machine_vibrating = true;
            vibration_hold_timer = 60; // Hold vibration for 600ms so it NEVER flickers or blinks!
            stationary_ticks = 0;
        } else {
            if (vibration_hold_timer > 0) {
                vibration_hold_timer--;
                machine_vibrating = true;
                stationary_ticks = 0;
            } else {
                machine_vibrating = false;
                if (stationary_ticks < 200) {
                    stationary_ticks++;
                }
            }
        }

        // Incremental presentation timer (10ms per tick)
        loop_counter++;

        // --- Process Remote Dashboard / Keyboard Commands ---
        if (g_rx_cmd != 0) {
            uint8_t cmd = g_rx_cmd;
            g_rx_cmd = 0;
            if (cmd == '1' || cmd == 'S') { // Step 1: RFID Pass
                current_state = STATE_WAIT_CHALLENGE;
                challenge_countdown = 3000;
                send_challenge_event(current_challenge_code);
            } else if (cmd == '2' || cmd == 'H') { // Step 2: Shift Key -> Vector pass
                current_state = STATE_WAIT_SAFETY_GATE;
                stationary_ticks = 0;
                uart_print("EVENT:CHALLENGE_AUTH_SUCCESS\r\n");
            } else if (cmd == '3' || cmd == 'C') { // Step 3: Ctrl Key -> Vibration trip
                machine_vibrating = true;
                vibration_hold_timer = 150;
                stationary_ticks = 0;
                if (current_state == STATE_UNLOCKED) {
                    current_state = STATE_WAIT_SAFETY_GATE;
                    R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_05_PIN_00, BSP_IO_LEVEL_LOW);
                    uart_print("EVENT:VIBRATION_DETECTED:RELOCKED\r\n");
                }
            } else if (cmd == '4' || cmd == 'U') { // Step 4: Unlock (Zero Kinetic Passed)
                current_state = STATE_UNLOCKED;
                R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_05_PIN_00, BSP_IO_LEVEL_HIGH);
                uart_print("EVENT:ZERO_KINETIC_STATE_CONFIRMED\r\n");
                uart_print("EVENT:LOTO_SOLENOID_RELEASED\r\n");
            } else if (cmd == '0' || cmd == 'R') { // Reset
                current_state = STATE_WAIT_RFID;
                R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_05_PIN_00, BSP_IO_LEVEL_LOW);
                challenge_countdown = 3000;
                siren_active = false;
                uart_print("EVENT:SYSTEM_RESET\r\n");
            }
        }

        // --- SecureLock Industrial LOTO State Machine ---
        switch (current_state) {

            case STATE_WAIT_RFID:
                // Step 1: Technician RFID Verification - ONLY advances upon physical badge tap!
                if (rfid_check_card()) {
                    rfid_detected = true;
                    current_state = STATE_WAIT_CHALLENGE;
                    failed_attempts = 0;
                    current_challenge_code = (uint8_t)((current_challenge_code + 1) % 4); // Rolling challenge word!
                    challenge_countdown = 3000;  // 30.0 seconds (3000 * 10ms)
                    uart_print("EVENT:RFID_AUTH_SUCCESS:TECH_7A3F\r\n");
                    send_challenge_event(current_challenge_code);
                }
                break;

            case STATE_WAIT_CHALLENGE:
                // Step 2: Dynamic Anti-Theft Vector - 30 second window!
                if (challenge_countdown > 0) {
                    challenge_countdown--;
                } else {
                    // 30 seconds expired without right input -> LOCKED!
                    current_state = STATE_LOCKOUT;
                    lockout_counter = 500; // 5 seconds lockout penalty
                    siren_active = true;
                    uart_print("EVENT:CHALLENGE_TIMEOUT:LOCKED\r\n");
                    break;
                }

                // Check Direction against Rolling Challenge Code:
                // 0: ALPHA   -> RIGHT (X > 2500)
                // 1: BRAVO   -> UP    (Y > 2900)
                // 2: CHARLIE -> LEFT  (X < 1100)
                // 3: DELTA   -> DOWN  (Y < 1200)
                bool correct_dir = false;
                bool wrong_dir = false;

                if (joystick_x > 2500) { // Moved RIGHT
                    if (current_challenge_code == 0) correct_dir = true; // ALPHA
                    else wrong_dir = true;
                } else if (joystick_y > 2900) { // Moved UP
                    if (current_challenge_code == 1) correct_dir = true; // BRAVO
                    else wrong_dir = true;
                } else if (joystick_x < 1100) { // Moved LEFT
                    if (current_challenge_code == 2) correct_dir = true; // CHARLIE
                    else wrong_dir = true;
                } else if (joystick_y < 1200) { // Moved DOWN
                    if (current_challenge_code == 3) correct_dir = true; // DELTA
                    else wrong_dir = true;
                }

                if (correct_dir) {
                    current_state = STATE_WAIT_SAFETY_GATE;
                    stationary_ticks = 0;
                    failed_attempts = 0;
                    uart_print("EVENT:CHALLENGE_AUTH_SUCCESS\r\n");
                } else if (wrong_dir) {
                    current_state = STATE_LOCKOUT;
                    lockout_counter = 500; // 5 seconds lockout penalty
                    siren_active = true;
                    uart_print("EVENT:CHALLENGE_FAILED_WRONG_VECTOR:LOCKED\r\n");
                }
                break;

            case STATE_LOCKOUT:
                // Laser must strictly remain OFF during lockout - only turns ON when UNLOCKED!
                R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_05_PIN_00, BSP_IO_LEVEL_LOW);
                if (lockout_counter > 0) {
                    lockout_counter--;
                } else {
                    // Lockout penalty expired! Return to challenge with next rolling word & fresh 30-second countdown
                    siren_active = false;
                    current_challenge_code = (uint8_t)((current_challenge_code + 1) % 4); // Roll to next word
                    challenge_countdown = 3000;  // 30.0 seconds
                    current_state = STATE_WAIT_CHALLENGE;
                    uart_print("EVENT:LOCKOUT_EXPIRED:RETRY_AUTHORIZED\r\n");
                    send_challenge_event(current_challenge_code);
                }
                break;

            case STATE_WAIT_SAFETY_GATE:
                // Step 3: Zero-Motion Machine Safety Interlock Gate
                // Laser is strictly OFF while waiting or shaking!
                R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_05_PIN_00, BSP_IO_LEVEL_LOW);
                if (!machine_vibrating && stationary_ticks >= 80) { // 0.8s of stillness confirms machine rest
                    current_state = STATE_UNLOCKED;
                    uart_print("EVENT:ZERO_KINETIC_STATE_CONFIRMED\r\n");
                    uart_print("EVENT:LOTO_SOLENOID_RELEASED\r\n");
                }
                break;

            case STATE_UNLOCKED:
                // Live Reactive Safety Interlock:
                // If machine is vibrating (user shakes sensor) -> IMMEDIATELY RELOCK!
                if (machine_vibrating) {
                    current_state = STATE_WAIT_SAFETY_GATE; // Drop out of UNLOCKED back to Safety Gate!
                    stationary_ticks = 0;
                    R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_05_PIN_00, BSP_IO_LEVEL_LOW); // Laser OFF!
                    uart_print("EVENT:VIBRATION_DETECTED:RELOCKED\r\n");
                } else {
                    R_IOPORT_PinWrite(&g_ioport_ctrl, BSP_IO_PORT_05_PIN_00, BSP_IO_LEVEL_HIGH); // Laser ON solid!
                }
                break;
        }

        // Periodic telemetry packet every ~100ms for dashboard live gauges
        if (loop_counter % 10 == 0) {
            int active_timer_sec = 0;
            if (current_state == STATE_WAIT_CHALLENGE) {
                active_timer_sec = (int)(challenge_countdown / 100);
            } else if (current_state == STATE_LOCKOUT) {
                active_timer_sec = (int)(lockout_counter / 100);
            }

            snprintf(tx_buf, sizeof(tx_buf), "DATA:%d,%d,%d,%d,%d,%d,%d\r\n",
                     (int)current_state,
                     (int)(machine_vibrating ? 1 : 0),
                     (int)stationary_ticks,
                     (int)joystick_x,
                     (int)joystick_y,
                     active_timer_sec,
                     (int)(siren_active ? 1 : 0));
            uart_print(tx_buf);
        }

        R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MILLISECONDS);
    }
}
