# LED Strip Simple Encoder

A comprehensive guide to understanding how WS2812 RGB LEDs work with ESP32S3 RMT peripheral using a simple callback-based encoder.

## Table of Contents

- [Overview](#overview)
- [How RGB LEDs Work](#how-rgb-leds-work)
- [The WS2812 Protocol](#the-ws2812-protocol)
- [Understanding the RMT Peripheral](#understanding-the-rmt-peripheral)
  - [Understanding RMT_LED_STRIP_RESOLUTION_HZ](#understanding-rmt_led_strip_resolution_hz)
- [The Encoding Process](#the-encoding-process)
- [Daisy Chain: How LEDs Communicate](#daisy-chain-how-leds-communicate)
- [Timing Breakdown](#timing-breakdown)
- [Log Output Explained](#log-output-explained)
- [Important Notes for Developers](#important-notes-for-developers)

---

## Overview

This project demonstrates how to control a strip of **24 WS2812 RGB LEDs** using the ESP32's **RMT (Remote Control Transceiver)** peripheral. The RMT generates precise electrical pulses that the LEDs interpret as color data.

### Key Specifications

| Parameter | Value | Description |
|-----------|-------|-------------|
| RMT Resolution | 10 MHz | 1 tick = 0.1 microseconds |
| GPIO Pin | 48 | Data output pin |
| Number of LEDs | 24 | LEDs in the strip |
| Bytes per LED | 3 | Green + Red + Blue (GRB order!) |
| Total Bytes | 72 | 24 LEDs × 3 colors |
| Frame Duration | 20 ms | 50 FPS animation |

---

## How RGB LEDs Work

Each WS2812 LED contains **three tiny colored lights** inside:

```
┌─────────────────────────────────────┐
│           WS2812 LED                │
│                                     │
│    🔴 Red    🟢 Green    🔵 Blue   │
│    (0-255)   (0-255)    (0-255)     │
│                                     │
│    Mix these three to create        │
│    any color of the rainbow!        │
└─────────────────────────────────────┘
```

### Color Mixing Examples

| Green | Red | Blue | Result |
|-------|-----|------|--------|
| 128 | 237 | 26 | 🟠 Orange |
| 234 | 133 | 24 | 🟡 Yellow |
| 243 | 24 | 116 | 🟢 Cyan-green |
| 145 | 10 | 220 | 🔵 Blue |
| 31 | 104 | 238 | 🟣 Purple |
| 6 | 220 | 155 | 🔴 Pink/Magenta |

**Important:** WS2812 uses **GRB order** (Green-Red-Blue), not RGB!

---

## The WS2812 Protocol

The WS2812 LEDs communicate using a **timing-based protocol** - similar to Morse code. They distinguish between 0s and 1s by measuring pulse durations:

### Bit Encoding

| To Send... | ESP32 Does... | Timing |
|------------|---------------|--------|
| **Bit 0** | Short HIGH + Long LOW | 0.3μs HIGH + 0.9μs LOW |
| **Bit 1** | Long HIGH + Short LOW | 0.9μs HIGH + 0.3μs LOW |
| **RESET** | Stay LOW | 50μs LOW (end of frame) |

### Visual Representation

```
Bit "0" (Short-Long):        Bit "1" (Long-Short):
    ┌──┐                         ┌──────┐
    │  │                         │      │
────┘  └──────────           ────┘      └────
   0.3μs   0.9μs                0.9μs  0.3μs

   Total: 1.2μs                 Total: 1.2μs
```

### RMT Symbol Configuration

```c
// Bit 0: Short HIGH (0.3μs) + Long LOW (0.9μs)
static const rmt_symbol_word_t ws2812_zero = {
    .level0 = 1, .duration0 = 3,   // 3 ticks = 0.3μs HIGH
    .level1 = 0, .duration1 = 9,   // 9 ticks = 0.9μs LOW
};

// Bit 1: Long HIGH (0.9μs) + Short LOW (0.3μs)
static const rmt_symbol_word_t ws2812_one = {
    .level0 = 1, .duration0 = 9,   // 9 ticks = 0.9μs HIGH
    .level1 = 0, .duration1 = 3,   // 3 ticks = 0.3μs LOW
};

// Reset: 50μs of LOW signal
static const rmt_symbol_word_t ws2812_reset = {
    .level0 = 0, .duration0 = 250, // 25μs LOW
    .level1 = 0, .duration1 = 250, // 25μs LOW (total 50μs)
};
```

---

## Understanding the RMT Peripheral

The **RMT (Remote Control Transceiver)** is a special hardware peripheral in ESP32 that generates precise timing pulses without CPU intervention.

### Why Use RMT?

1. **Precision**: Can generate pulses accurate to 0.1 microseconds
2. **Non-blocking**: Hardware generates pulses while CPU does other tasks
3. **Perfect for protocols** like WS2812 that require exact timing

### RMT Channel Configuration

```c
rmt_tx_channel_config_t tx_chan_config = {
    .clk_src = RMT_CLK_SRC_DEFAULT,     // Usually APB 80MHz
    .gpio_num = 48,                      // Output pin
    .mem_block_symbols = 64,             // Buffer size
    .resolution_hz = 10000000,           // 10MHz = 0.1μs per tick
    .trans_queue_depth = 4,              // Pending transactions
};
```

### Understanding RMT_LED_STRIP_RESOLUTION_HZ

This value defines the **RMT clock resolution** - how much time each "tick" represents.

#### Basic Formula

```
Time per tick = 1 / RMT_LED_STRIP_RESOLUTION_HZ (in seconds)
```

| Resolution | 1 Tick = | Precision |
|------------|----------|-----------|
| **10 MHz** (current) | 0.1 μs | ✅ Ideal for WS2812 |
| 20 MHz | 0.05 μs | More precise, but uses more memory |
| 5 MHz | 0.2 μs | Less precise |
| 1 MHz | 1.0 μs | ⚠️ Too imprecise |

#### How It Affects WS2812 Symbols

The WS2812 timing requirements are **fixed** (defined by manufacturer):
- Bit 0: HIGH=0.3μs, LOW=0.9μs
- Bit 1: HIGH=0.9μs, LOW=0.3μs

The `duration` values in symbols are calculated like this:

```c
// With 10 MHz (1 tick = 0.1μs):
.duration0 = 0.3 * 10000000 / 1000000 = 3 ticks  // 0.3μs ✅
.duration1 = 0.9 * 10000000 / 1000000 = 9 ticks  // 0.9μs ✅

// If changed to 5 MHz (1 tick = 0.2μs):
.duration0 = 0.3 * 5000000 / 1000000 = 1.5 → 1 or 2 ticks  // ⚠️ Imprecise!
.duration1 = 0.9 * 5000000 / 1000000 = 4.5 → 4 or 5 ticks  // ⚠️ Imprecise!

// If changed to 20 MHz (1 tick = 0.05μs):
.duration0 = 0.3 * 20000000 / 1000000 = 6 ticks   // 0.3μs ✅
.duration1 = 0.9 * 20000000 / 1000000 = 18 ticks  // 0.9μs ✅
```

#### Visual Impact

```
Correct resolution (10 MHz):
Bit 0: ▄▄▄_________ (3 ticks HIGH, 9 ticks LOW) = 1.2μs ✅
Bit 1: ▄▄▄▄▄▄▄▄▄___ (9 ticks HIGH, 3 ticks LOW) = 1.2μs ✅

Resolution too low (1 MHz):
Bit 0: ▄_ (0.3 ticks → 0 HIGH?!) = ❌ LED doesn't understand!
Bit 1: ▄_ (0.9 ticks → 1 HIGH)   = ❌ No difference from bit 0!

Resolution too high (40 MHz):
Works, but uses more memory for the same result.
```

#### Consequences of Wrong Values

| Resolution | Result |
|------------|--------|
| **Too low** (< 5 MHz) | LEDs flicker incorrectly, wrong colors, or don't light up |
| **Correct** (10 MHz) | ✅ Works perfectly |
| **Too high** (> 40 MHz) | Works, but wastes resources |
| **Above limit** | ESP32 may not be able to generate the clock |

#### Why 10 MHz is Ideal

1. **Exact division**: 0.3μs = 3 ticks, 0.9μs = 9 ticks (integer numbers!)
2. **Sufficient precision**: 0.1μs per tick is good for WS2812
3. **Efficiency**: Doesn't waste memory with excessive resolution
4. **Error margin**: WS2812 tolerates ±150ns, and 0.1μs = 100ns granularity

#### Summary

| Action | Result |
|--------|--------|
| Decrease resolution | ⚠️ Imprecise pulses → LEDs don't work |
| Increase resolution | ✅ Works, but uses more memory |
| Keep at 10 MHz | ✅ Ideal for WS2812 |

**Recommendation:** Keep at **10 MHz** - it's the optimized value for WS2812 LEDs!

---

## The Encoding Process

### Converting Colors to Electrical Pulses

The encoder callback converts byte data (colors) into RMT symbols (electrical pulses):

```
┌─────────────────────────────────────────────────────────────────┐
│                    ENCODING PROCESS                             │
├─────────────────────────────────────────────────────────────────┤
│                                                                 │
│  1. Calculate colors       2. Convert to binary                 │
│     ┌───────────┐              ┌───────────┐                    │
│     │ G=128     │              │ 10000000  │                    │
│     │ R=237     │     ───►     │ 11101101  │                    │
│     │ B=26      │              │ 00011010  │                    │
│     └───────────┘              └───────────┘                    │
│                                                                 │
│  3. Generate pulses        4. LEDs display color                │
│     ┌───────────┐              ┌───────────┐                    │
│     │ H L L L L │              │    🟠     │                    │
│     │ L L L L   │     ───►     │  LED lit  │                    │
│     │ ...       │              │   up!     │                    │
│     └───────────┘              └───────────┘                    │
│                                                                 │
│  Total time: ~1ms for 24 LEDs!                                  │
└─────────────────────────────────────────────────────────────────┘
```

### Example: Encoding the Value 128

```
Decimal: 128
Binary:  1 0 0 0 0 0 0 0
         │ │ │ │ │ │ │ │
         ▼ ▼ ▼ ▼ ▼ ▼ ▼ ▼
Symbols: H L L L L L L L

H = Long pulse (bit 1) = ▄▄▄▄_
L = Short pulse (bit 0) = ▄____

Resulting waveform:
▄▄▄▄_ ▄_ ▄_ ▄_ ▄_ ▄_ ▄_ ▄_
```

### Symbol Count Calculation

| Component | Count | Explanation |
|-----------|-------|-------------|
| LEDs | 24 | Lights in the strip |
| Colors per LED | 3 | Green + Red + Blue |
| Total Bytes | 72 | 24 × 3 = 72 numbers to send |
| Total Bits | 576 | 72 × 8 = 576 pulses |
| Symbols | 577 | 576 + 1 (reset signal) |

---

## Daisy Chain: How LEDs Communicate

### The Secret: Serial Connection

WS2812 LEDs are connected **in series**, like a train:

```
                    Data Wire (GPIO 48)
                           │
                           ▼
┌─────────┐    ┌─────────┐    ┌─────────┐    ┌─────────┐
│  LED 0  │───►│  LED 1  │───►│  LED 2  │───►│  LED 3  │───► ...
│  (1st)  │    │  (2nd)  │    │  (3rd)  │    │  (4th)  │
└─────────┘    └─────────┘    └─────────┘    └─────────┘
   "Takes        "Takes        "Takes        "Takes
   first 24      next 24       next 24       next 24
   bits"         bits"         bits"         bits"
```

### The Trick: Each LED "Eats" Its Data and Passes the Rest

Think of it like a **game of telephone** where each child only listens to the first 24 words and passes the rest:

```
ESP32 sends 576 bits in sequence:
━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━►

      ┌─────────────────────────────────────────────┐
      │ G0 R0 B0 │ G1 R1 B1 │ G2 R2 B2 │ ... │RESET │
      └─────────────────────────────────────────────┘
         │           │           │
         ▼           │           │
      ┌──────┐       │           │
      │LED 0 │ "These 24 bits are mine!"
      │      │ (stores G0, R0, B0)
      └──────┘       │           │
                     ▼           │
                  ┌──────┐       │
                  │LED 1 │ "The next 24 are mine!"
                  │      │ (stores G1, R1, B1)
                  └──────┘       │
                                 ▼
                              ┌──────┐
                              │LED 2 │ "Now it's my turn!"
                              │      │ (stores G2, R2, B2)
                              └──────┘
```

### Data Organization

```
┌──────────────────── 577 TOTAL SYMBOLS ──────────────────────┐
│                                                              │
│  LED 0        LED 1        LED 2             LED 23   RESET │
│ ┌──────┐    ┌──────┐    ┌──────┐           ┌──────┐  ┌───┐  │
│ │24bits│    │24bits│    │24bits│    ...    │24bits│  │ 1 │  │
│ │G R B │    │G R B │    │G R B │           │G R B │  │sym│  │
│ └──────┘    └──────┘    └──────┘           └──────┘  └───┘  │
│                                                              │
│ bits 1-24   bits 25-48  bits 49-72        bits 553-576  577 │
└──────────────────────────────────────────────────────────────┘
```

### Inside Each WS2812 LED

Each LED has a **tiny intelligent chip** embedded:

```
┌─────────────────────────────────────────────────────────────┐
│                    INSIDE THE WS2812 LED                    │
├─────────────────────────────────────────────────────────────┤
│                                                             │
│   ┌─────────────┐     ┌─────────────┐     ┌─────────────┐   │
│   │  Memory     │     │    PWM      │     │    LEDs     │   │
│   │  24 bits    │────►│ Controller  │────►│  R  G  B    │   │
│   │ (G, R, B)   │     │             │     │  🔴 🟢 🔵  │   │
│   └─────────────┘     └─────────────┘     └─────────────┘   │
│         ▲                                                   │
│         │                                                   │
│   ┌─────┴─────┐                                             │
│   │   Bit     │  "Received 24 bits? Store them and          │
│   │  Counter  │   pass the rest to the next LED!"           │
│   └───────────┘                                             │
│                                                             │
│  Input ────────────────────────────────────► Output         │
│  (data)     (passes remaining data)         (to next)       │
└─────────────────────────────────────────────────────────────┘
```

---

## Timing Breakdown

### Complete Timing Diagram

```
                           TIME
     0μs              30μs             60μs            ~770μs
      │                 │                │                 │
      ▼                 ▼                ▼                 ▼
      ├─────────────────┼────────────────┼─────────────────┤
      │     LED 0       │     LED 1      │      ...        │
      │   24 bits       │   24 bits      │                 │
      │   (~30μs)       │   (~30μs)      │                 │
      ├─────────────────┼────────────────┼─────────────────┤
      │                 │                │                 │
      │ G=128 (8 bits)  │                │                 │
      │ R=237 (8 bits)  │                │                 │
      │ B=26  (8 bits)  │                │                 │
      │                 │                │                 │
      └─────────────────┴────────────────┴─────────────────┘

      Each bit: ~1.2μs (0.3μs + 0.9μs or 0.9μs + 0.3μs)
      24 bits × 1.2μs = ~30μs per LED
      24 LEDs × 30μs = ~720μs for entire strip
      + 50μs RESET = ~770μs total (~0.77ms)
```

### Timing Summary

| Metric | Value | Description |
|--------|-------|-------------|
| ~30μs/LED | 24 × 1.2μs | Time to send 1 LED's data |
| ~720μs | 24 × 30μs | Time for all 24 LEDs |
| ~770μs total | 720 + 50 | Including reset signal |
| 50 FPS | 1000/20ms | Animation frame rate |

---

## Why is the RESET Important?

```
Without RESET:
ESP32: "128-237-26-165-214-13-199..." (non-stop)
LEDs: "?????? When does the next frame start??????"

With RESET (50μs of silence):
ESP32: "128-237-26-165-214-13-199...SILENCE...128-237-26..."
LEDs: "Ahh! Long silence = frame ended, display colors now!"
                                    ↓
                            ALL LEDs UPDATE
                            SIMULTANEOUSLY! ✨
```

The RESET ensures all LEDs **display their colors at the same time**, creating a coherent image!

---

## Log Output Explained

### Initialization Phase

```
I (270) example:     LED Strip Simple Encoder Example
I (290) WS2812: RMT Resolution: 10000000 Hz (1 tick = 0.10 us)
I (300) WS2812: Number of LEDs: 24
I (300) WS2812: Bytes per LED: 3 (G, R, B) - GRB order!
```

The ESP32 configures the RMT peripheral with 10MHz resolution (each tick = 0.1μs).

### Frame Processing

```
I (440) example: >>> Frame 0 - Calculating LED colors <<<
I (450) WS2812: LED[ 0]: G=128 R=237 B= 26 (angle=0.00 rad)
```

Each frame calculates new color values using sine waves to create the rainbow effect.

### Encoding Preview

```
I (500) Encoder: Byte[ 0] -> LED[0].Green (G)    = 128
I (500) Encoder:          Binary: 10000000
I (510) Encoder:          Symbols: H L L L L L L L (H=long pulse, L=short pulse)
```

Shows how each byte is converted to binary and then to RMT symbols.

---

## Important Notes for Developers

### ⚠️ ISR Safety

The `encoder_callback` runs in **interrupt context (ISR)**. You **CANNOT** use:

- `ESP_LOGI`, `printf` (use locks/mutexes)
- `malloc`, `new` (memory allocation)
- Any blocking functions
- Non-ISR-safe FreeRTOS APIs

**Solution:** Do all logging BEFORE calling `rmt_transmit()`.

### 💡 Key Takeaways

1. **GRB Order**: WS2812 uses Green-Red-Blue, not RGB!
2. **Serial Data**: All data goes through a single wire
3. **Self-Clocking**: Each LED counts 24 bits then passes the rest
4. **Precise Timing**: 0.6μs difference between bit 0 and bit 1
5. **50μs Reset**: Signals end of frame to all LEDs

---

## Hardware Setup

```
ESP32-S3                    WS2812 LED Strip
┌──────────┐               ┌─────────────────┐
│          │               │                 │
│  GPIO 48 ├───────────────┤ DIN             │
│          │               │                 │
│      GND ├───────────────┤ GND             │
│          │               │                 │
│      5V  ├───────────────┤ VCC             │
│          │               │                 │
└──────────┘               └─────────────────┘
```

---

*This documentation was created to help understand the WS2812 LED protocol and ESP32's RMT peripheral for educational purposes.*
