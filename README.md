# gpu-checkup

[![CI](https://github.com/Yashvardhan0505/gpu-checkup/actions/workflows/ci.yml/badge.svg)](https://github.com/Yashvardhan0505/gpu-checkup/actions/workflows/ci.yml) [![Latest release](https://img.shields.io/github/v/release/Yashvardhan0505/gpu-checkup)](https://github.com/Yashvardhan0505/gpu-checkup/releases/latest)

A health checkup for NVIDIA GPUs on Windows, desktop or laptop. One command runs a little over a minute of tests: hand-written CUDA kernels, live telemetry from the driver, and the Windows driver error log. You get PASS / WARN / FAIL for each check and an HTML report you can open and share.

It answers one question: **is this card healthy, and does it perform the way this model should?** That matters most when you buy a used or ex-mining card, rent a cloud GPU, or chase random crashes. It also checks that the card **is the model it claims to be**: the chip, SM count, memory bus and VRAM are compared with a table of every GeForce GTX 10 to RTX 50 model, so a cheaper GPU with a renamed VBIOS is caught. During the heat test it also watches the **hot spot**, the hottest point on the chip, which shows dried thermal paste or a badly seated cooler long before the normal temperature does. Run it again later with `--compare` to see what changed since the last checkup.

**Download:** [`gpu-checkup.exe` from the latest release](https://github.com/Yashvardhan0505/gpu-checkup/releases/latest). It needs only the NVIDIA driver, nothing to install. Run it from a terminal, or double-click it. See [Download and SmartScreen](#download-and-smartscreen) if Windows warns about it.

## Where it fits

gpu-checkup does not replace the established tools; it answers a different question in one run.

| You want to | Use |
|---|---|
| A yes/no health verdict in plain English, with a shareable report, for a used card, a new laptop or a crashing PC | **gpu-checkup** |
| Know whether the card is the model it claims to be (a renamed, VBIOS-flashed fake) | **gpu-checkup** (card identity check) |
| See what changed since an earlier checkup: after a repaste, a driver update, or months of use | **gpu-checkup** (`--compare`) |
| Stress-test for hours, tune an overclock, or test the CPU and power supply too | OCCT |
| Watch every sensor in the PC live | HWiNFO |
| The maximum possible GPU heat (a power virus) | FurMark |

## A real run: RTX 5050 Laptop GPU

![Report header from a real RTX 5050 Laptop GPU. The fans spin at a speed set by the 71 °C heat-test peak, and the light shows the verdict.](docs/real/rtx5050-laptop_hero.gif)

A one-minute checkup on a real laptop (Windows 11, driver 621.24, CUDA 13.5, 27 Nov 2026), plugged in:

| | Result |
|---|---|
| Verdict | **Healthy**: 11 passed, 0 warnings, 0 failed |
| VRAM | No errors in 6.0 GB with 13 patterns, and in 6.6 GB with `--vram-pct 95` |
| Compute correctness | FP32 and tensor-core results exact on all 20 SMs, cold and in 6 checks at full heat |
| FP32 throughput | 14.04 TFLOPS, 97% of the peak for its 2820 MHz clock |
| Memory bandwidth | 307 GB/s of 384 GB/s spec (80%) |
| PCIe | 26.2 GB/s host to GPU at Gen5 x8, normal for a laptop |
| Heat test | 71 °C peak at 55 W, no throttling. With 0.2.1's game-like load (4 Dec): 81 °C at 97 W, still no throttling |

Full reports: [quick checkup](https://yashvardhan0505.github.io/gpu-checkup/real/rtx5050-laptop_quick-checkup.html) and [VRAM test at 95%](https://yashvardhan0505.github.io/gpu-checkup/real/rtx5050-laptop_vram95.html). The raw files, including the JSON data, are in [`docs/real/`](docs/real/); the GPU's unique ID was removed before publishing.

<details>
<summary>Screenshot of the full report</summary>

![Full report from the real RTX 5050 Laptop GPU run](docs/real/rtx5050-laptop_report.png)

</details>

## Fault-detection demo (simulator)

A healthy GPU cannot show what a failing one looks like, so the built-in simulator can plant faults. This is its real output with `--sim-faults thermal,pcie`; the numbers are synthetic:

```
gpu-checkup 0.2.2  quick (custom) checkup  [SIMULATED GPU]
GPU 0: Simulated GeForce RTX 3060 | sm_86 (8.6) | 28 SMs | 12.0 GB | driver 581.80 (simulated)

  INFO   GPU details                   Simulated GeForce RTX 3060, 12.0 GB, driver 581.80 (simulated)
         - This GPU drives a display, so Windows keeps part of its VRAM and the VRAM test cannot cover all of it.
  PASS   Card identity                 Hardware matches a genuine GeForce RTX 3060 (28 SMs, 192-bit, 12 GB)
  PASS   Power limit                   At default (170 W)
  SKIP   Memory error counters         Not reported by this GPU (normal for GeForce cards)
         - The VRAM pattern test below is the memory check that applies to this card.
  WARN   PCIe link & transfer speed    Host->GPU 6.3 GB/s, GPU->host 6.4 GB/s at Gen3 x8
         - Under load the link ran at Gen3 x8, but this GPU and slot can do Gen4 x16. Common causes: a riser cable, a card that is not fully seated, dirty contacts, or the PCIe setting in the BIOS.
  PASS   Memory bandwidth              322 GB/s of 360 GB/s spec (89%)
  PASS   FP32 compute throughput       12.92 TFLOPS, 95% of peak at 1898 MHz
  PASS   Tensor-core correctness       All 7168 results exact across 28 SMs
  PASS   FP32 correctness (every SM)   All 28672 results exact across 28 SMs
  PASS   VRAM integrity                No errors in 128 MB (13 patterns)
  WARN   Heat test                     The GPU throttled for heat 11% of the time.
         - The hot spot reached 101 C. NVIDIA GPUs start slowing themselves down a little above 100 C.
         - The card sat at its power limit 39% of the time. That is normal under full load.
         - The temperature was still climbing at the end (+2.7 C in the last stretch). Run --full for a 10-minute test that reaches a steady temperature.
         - This test loads the tensor cores, FP32 units and memory at the same time, like a demanding game. Power-virus tests (FurMark, OCCT) can still run hotter.
  PASS   VRAM integrity (hot)          No errors in 128 MB (4 patterns)
  SKIP   Driver error history          Not scanned in simulation mode
  PASS   Errors during the checkup     No new driver errors or error counters during the checkup

Verdict: WARN  Needs a look. Usable, with 2 warnings to review (simulated GPU).
Finished in 73 s.
```
![Report from the simulator with two planted faults](docs/report-screenshot.png)

Simulator reports: [with warnings](https://yashvardhan0505.github.io/gpu-checkup/sample-report-warnings.html) (compared with the healthy run), [healthy](https://yashvardhan0505.github.io/gpu-checkup/sample-report-healthy.html) [a fake card](https://yashvardhan0505.github.io/gpu-checkup/sample-report-fake.html) and [a cooler with poor contact](https://yashvardhan0505.github.io/gpu-checkup/sample-report-hotspot.html) (hot spot). All reports are also in [`docs/`](docs/); GitHub shows HTML files as source, so open the links above or download a file and open it in a browser.

## Is it a fake?

Fake GPUs sold online are usually an old, cheap chip whose firmware (VBIOS) was edited to show the name of a better card. Windows, GPU-Z's name field and the driver all repeat that name. The chip itself cannot lie about its architecture or how many SMs it has, so the **Card identity** check compares what CUDA reports from the hardware with the model the name claims:

| Finding | Result |
|---|---|
| The architecture differs from the model's (for example sm_61 on a card named RTX 3060) | **FAIL**: not the card it claims to be |
| Far fewer SMs than any version of that model (less than 80%) | **FAIL** |
| SMs, memory bus or VRAM size match no known version of the model | **WARN**: could be a regional or OEM version missing from the table, or modified firmware |
| A desktop card whose memory is rated below 85% of the reference card | **WARN**: slower memory type or downclocked VBIOS |
| Model not in the table (workstation, datacenter, very old cards) | INFO, with the hardware listed for you to compare |

Fakes that also claim more VRAM than they have are caught by the VRAM test: the missing memory aliases onto real memory, and the address-in-address pattern reports it. The table is in [`src/gpu_db.cpp`](src/gpu_db.cpp) and covers models with more than one configuration (RTX 2060 6/12 GB, RTX 3050 8 GB/6 GB/OEM, RTX 3060 12/8 GB, GTX 1060 3/5/6 GB and others). Corrections and additions are welcome.

The simulator shows what a fake looks like with `--sim-faults fake`: a 3060-class chip that calls itself an RTX 3080 Ti.

```
gpu-checkup 0.2.2  quick (custom) checkup  [SIMULATED GPU]
GPU 0: Simulated GeForce RTX 3080 Ti | sm_86 (8.6) | 28 SMs | 12.0 GB | driver 581.80 (simulated)

  FAIL   Card identity                 Hardware does not match a GeForce RTX 3080 Ti: 28 SMs instead of 80, a 192-bit memory bus instead of 384-bit
         - This chip has far fewer SMs than any GeForce RTX 3080 Ti NVIDIA made (80 or more). The name comes from the card's firmware (VBIOS), which can be edited, so this is most likely a cheaper GPU sold as a GeForce RTX 3080 Ti.
         - Fake cards often also claim more memory than they have. The VRAM test's address-in-address pattern catches that: the missing memory shows up as address errors.
  ...
Verdict: FAIL  Problems found. 1 check failed (simulated GPU).
```

## Compare runs over time

Every JSON report keeps its measurements, so a later run can be compared with it:

```bat
build\gpu-checkup.exe --compare gpu-checkup_NVIDIA-GeForce-RTX-3060_20261127-033645.json
```

The console lists what changed beyond normal run-to-run variation (all measurements with `--verbose`), and the HTML report gets a before/after table. This is the warnings sample above compared with the healthy one, with `--verbose` so the unchanged measurements are listed too. Like a real card, the simulator never measures exactly the same twice: those drift by a percent or so, and only the planted faults count as worse:

```
Compared with sample-report-healthy.json (2026-12-04 02:34:38, quick (custom), gpu-checkup 0.2.0):
  GPU power limit                             170 W -> 170 W          0%         same
  PCIe host to GPU                        24.2 GB/s -> 6.3 GB/s       -74%       worse
  PCIe GPU to host                        25.8 GB/s -> 6.4 GB/s       -75%       worse
  Memory bandwidth                         324 GB/s -> 322 GB/s       -1%        same
  FP32 throughput                      13.06 TFLOPS -> 12.92 TFLOPS   -1%        same
  SM clock (FP32 test)                     1917 MHz -> 1892 MHz       -1%        same
  Tensor-core wrong results                       0 -> 0              0          same
  FP32 wrong results                              0 -> 0              0          same
  VRAM errors                                     0 -> 0              0          same
  Heat test length                             61 s -> 61 s           0%         same
  Heat test peak temperature                   70 C -> 85 C           +15 C      worse
  Heat test SM clock (last third)          1897 MHz -> 1830 MHz       -4%        same
  Heat test average power                     166 W -> 167 W          0%         same
  Heat test peak fan speed                      68% -> 91%            +23 points worse
  Heat test time thermally throttled             0% -> 10%            +10 points worse
  Wrong results while hot                         0 -> 0              0          same
  VRAM errors (hot)                               0 -> 0              0          same
  PCIe link & transfer speed: PASS -> WARN
  Heat test: PASS -> WARN
Since then: 5 worse, 0 better, 12 about the same.
```

A change counts when it is larger than the measurement normally varies: 5% for bandwidth, FP32 and clocks, 10% for PCIe and power (on a laptop a PCIe change beyond 30% is shown as changed, not better or worse, because laptop transfer speed swings between runs; the PCIe check itself still warns when it is too slow), 3 °C for temperature, 10 points for fan speed, 5 points for time throttled, and any change in an error count. Use it before and after a repaste or new thermal pads, after a driver update, or every few months to see whether a card is wearing out. Reports from 0.1.x work too: their numbers are read back from the report text. The report notes when the two runs were on different GPUs or used different modes (a quick heat test peaks cooler than a full one). When the GPU's power limit is lower than last time, it says so: on a laptop that means a lower power mode (Hybrid / Optimus GPU mode, or a quiet or battery profile), which slows transfers and heavy work too, so drops are not read as a failing GPU. It also notes when one heat test started from a much warmer GPU than the other (a warm room, other programs, or a laptop's power mode heating the shared cooler); a peak that moved no further than the starting temperature is then shown as changed, not worse. For the cleanest comparison, let the GPU idle for a few minutes before each run.

## Hot spot: the hottest point on the chip

The temperature most tools show comes from one sensor at the edge of the GPU chip. The **hot spot** is the hottest of the many sensors spread across the chip. On a healthy card under load it runs 10 to 20 °C above the edge temperature. When the thermal paste has dried or pumped out, or the cooler sits unevenly, part of the chip loses contact: the edge temperature can still look fine while the hot spot runs 30 °C or more above it. It is a common reason an older card gets loud, hot and slow, and a repaste fixes it.

The heat test reads the hot spot every half second alongside the GPU temperature, and on cards with GDDR6X or GDDR7 memory it also reads the **memory junction** temperature. The heat-test check warns when:

- the hot spot runs **more than 25 °C above** the GPU temperature (the median over the second half of the test, so the warm-up and single odd readings do not count): the cooler is not in good contact with the chip;
- the hot spot reaches **100 °C**;
- the memory reaches **100 °C** (GDDR6X and GDDR7 slow themselves down at about 105 to 110 °C; worn thermal pads are the usual cause).

The test also stops early if the hot spot reaches 110 °C. The report's temperature chart shows the hot spot (and memory) next to the GPU temperature, and `--compare` tracks the peak hot spot and the gap between runs, so a repaste shows up as an improvement.

Simulated with `--sim-faults hotspot` (a cooler with poor contact; [full report](https://yashvardhan0505.github.io/gpu-checkup/sample-report-hotspot.html)):

```
  WARN   Heat test                     The hot spot ran 34 C above the GPU temperature (up to 25 C is normal).
         - A big gap between the hot spot and the GPU temperature means the cooler is not drawing heat evenly from the chip. Dried or pumped-out thermal paste, or a cooler that sits unevenly, are the usual causes; a repaste usually fixes it.
         - The hot spot reached 105 C. NVIDIA GPUs start slowing themselves down a little above 100 C.
```

**Where it can be read.** NVML, NVIDIA's documented monitoring library, reports only the edge temperature. The hot spot and memory junction are read through an undocumented call in NVAPI, the NVIDIA driver's Windows interface (the same call HWiNFO, GPU-Z and LibreHardwareMonitor use). So:

| GPU | Hot spot | Memory junction |
|---|---|---|
| RTX 20, GTX 16, RTX 30, RTX 40 (Windows) | yes | GDDR6X cards (RTX 3070 Ti and up, RTX 4070 and up); not plain GDDR6 |
| RTX 50 (Windows) | **no**: NVIDIA hides it on Blackwell. HWiNFO and HWMonitor read it by lower-level means that gpu-checkup does not use | where the driver reports it |
| Older GPUs, or Linux | no | no |

Because the call is undocumented, every value is range-checked (a hot spot must read at or above the edge temperature) and a sensor that fails the check is not used. When a sensor is not available, the report says why. The JSON report keeps the raw sensor values under `device.thermal_sensors_raw`, so a layout that is read wrong can be fixed.

## What it checks

| Check | How | Fails or warns when |
|---|---|---|
| **Card identity** | The architecture, SM count, memory bus width and VRAM size from CUDA, compared with a table of GeForce models and their genuine configurations (see [Is it a fake?](#is-it-a-fake)). | The hardware is not what the name claims (fail), matches no known configuration (warn), or the memory is rated well below the reference card (warn). |
| **VRAM integrity** | CUDA kernels write and verify ~90% of free VRAM with address-in-address, walking 1s/0s, checkerboard, solid and random patterns, using moving inversions (verify P, write ~P, verify ~P). Every error is logged with its offset and the flipped bits. | Any bit is wrong. If almost every error is on one bit of the word, the report points to a single data line or memory chip. |
| **FP32 correctness (every SM)** | Each thread sums products of small integers stored in floats. Every partial sum stays far below 2^24, so the right answer is exact. Every block does the same work and records its SM id (`%smid`). | Any result differs from the integer reference. The report names the SM, so a faulty SM can be told apart from a faulty card. |
| **Tensor-core correctness** | WMMA FP16 to FP32 GEMMs on values in [-2, 2], which are exact, compared with an integer reference. Runs on every warp. Needs compute capability 7.0+. | Any element is wrong. |
| **Heat test** | 60 s (quick) or 10 min (full) under a game-like load: the tensor cores, FP32 units and memory all busy at once, in 30 ms launches (`--heat-load light` runs the lighter FP32 load of 0.2.0 and older). NVML is sampled every 0.5 s for temperature, clocks, power, fan and throttle reasons, and NVAPI for the [hot spot](#hot-spot-the-hottest-point-on-the-chip) and memory junction temperature where the GPU reports them. The exactness checks rerun every 10 s while the card is hot. A stretch where the GPU is busy but held at low clocks with no limit reported is reported as a power-saving state, with its length, clock and power. | Thermal or hardware slowdown throttling, peaks near the slowdown temperature, clocks sagging >15%, any wrong result while hot, a power-saving state for half the test or more, a hot spot more than 25 °C above the GPU temperature or at 100 °C, or memory at 100 °C. |
| **VRAM integrity (hot)** | Random and inversion patterns rerun right after the heat test. | Errors that only appear when hot (often worn thermal pads). |
| **Memory bandwidth** | Vectorised copy kernel, timed for about 0.4 s while NVML reads the memory clock, compared with spec: `2 x memory clock x bus width`. | Below 60% of spec (warn) or 40% (fail). |
| **FP32 throughput** | FMA kernel, judged **per clock**: measured TFLOPS ÷ (SMs × FP32 lanes × 2 × the measured SM clock). Low clocks and broken silicon are reported separately. | Below 70% of the per-clock peak. |
| **PCIe link & transfer speed** | Pinned host↔device copies after a second of warm-up, best of five runs per direction (each run is listed in the report), while NVML reports the link generation and width under load (links drop to a slower mode when idle). | The link runs at a lower generation than the GPU and slot support (desktop: riser, seating, BIOS; laptop: usually power saving), is narrower than x8, or transfers are slow for the link they got. x8 on a chip that reports x16 is treated as normal, because laptops and many x60-class cards are wired with 8 lanes. |
| **Power limit** | NVML current vs default limit. | Lowered limit on a desktop card, which is common on ex-mining cards. Laptop limits are shown for information: the laptop maker sets them. |
| **Power source** (laptops) | Windows power status at the start, every few seconds during the heat test, and at the end. | The laptop ran on battery for any part of the checkup, which understates speed and heat. |
| **Memory error counters** | ECC, retired pages and remapped rows where the GPU reports them (workstation and datacenter cards). | Uncorrectable errors, pending retirements or remaps. |
| **Driver error history** | Windows System log: `nvlddmkm` errors and display-driver resets (TDR, event 4101) in the 30 days before the checkup. Scanned after the speed tests, so the log query cannot get in the way of them. | Any found. They count as a warning, because unstable overclocks and game bugs also cause them. |
| **Errors during the checkup** | The same log and counters, checked again for anything new while the tests ran. PCIe replay counter delta. | New driver errors or ECC errors while under test (fail), or link retransmissions (warn). |

## Build (Windows)

Requirements:
- An NVIDIA GPU and a current driver.
- **CUDA Toolkit 11.6 or newer**.
- **Visual Studio 2019/2022** or the free **Build Tools for Visual Studio**, with the *Desktop development with C++* workload.

```bat
git clone https://github.com/Yashvardhan0505/gpu-checkup
cd gpu-checkup
build.bat            :: builds for the GPU in this PC
build.bat release    :: builds for every major GPU generation, so you can share the .exe
```

`build.bat` finds `nvcc` and sets up the MSVC environment itself (via `vswhere`), so it works from a normal Command Prompt. **In PowerShell** (the default terminal in Windows 11 and VS Code), put `.\` in front of programs in the current folder: `.\build.bat`, `.\build\gpu-checkup.exe`. Otherwise PowerShell says the command is not recognized. CMake also works: `cmake -B build && cmake --build build --config Release`.

## Download and SmartScreen

Each [release](https://github.com/Yashvardhan0505/gpu-checkup/releases) has a ready-built `gpu-checkup.exe` for every NVIDIA generation from GTX 10 on. It is not code-signed (a certificate costs money every year), so Windows SmartScreen may say "Windows protected your PC". Click **More info**, then **Run anyway**. To check that the file is the one published here, compare its SHA-256 with the value below:

```powershell
Get-FileHash .\gpu-checkup.exe -Algorithm SHA256
```

From 0.2.2 on, each release's notes list the SHA-256 of its `.exe`. Earlier:

| Release | SHA-256 of `gpu-checkup.exe` |
|---|---|
| 0.2.1 | `6a372b5ae0a87c29d6b0bb53cb46737f48036b8301fcb0fd99ae34d97674f320` |

Or build it yourself from source (below). The [CI](https://github.com/Yashvardhan0505/gpu-checkup/actions/workflows/ci.yml) also builds the `.exe` on every change to `main`, with its SHA-256, as a downloadable artifact.

## Use

```bat
build\gpu-checkup.exe            :: quick checkup, a little over a minute
build\gpu-checkup.exe --full     :: 10-minute heat test and 3 VRAM passes (use this before buying a used card)
build\gpu-checkup.exe --compare old.json  :: also show what changed since an earlier report
build\gpu-checkup.exe --heat-load light   :: the lighter 0.2.0 heat-test load, to compare with older reports
build\gpu-checkup.exe --list     :: list GPUs
build\gpu-checkup.exe --device 1 :: test the second GPU
build\gpu-checkup.exe --help
```

You can also double-click the exe. When it finishes it opens the HTML report and waits for Enter. Reports are saved as `gpu-checkup_<gpu>_<time>.html` and `.json` in the current folder (change it with `--out`). Close games and other GPU programs first. Ctrl+C stops early and still writes a report.

Exit codes: `0` healthy or warnings, `1` a check failed, `2` bad arguments, `3` the GPU could not be tested or a test could not finish.

## Laptops

Laptop GPUs are detected from the name ("Laptop GPU", "Max-Q", "Mobile") and judged by laptop rules:

- **PCIe x8 is normal.** NVML reports the chip's 16 lanes, but laptops usually wire the GPU with 8. Gen5 x8 has the same bandwidth as Gen4 x16: the RTX 5050 test laptop moved 26-27 GB/s host to GPU, 83-85% of the link's theoretical 31.5 GB/s, which is about as close as PCIe gets.
- **The power limit is the laptop maker's.** It is often far above the driver default (100 W vs 35 W on an RTX 5050 Laptop GPU), and Dynamic Boost moves power between CPU and GPU. That is not an overclock.
- **Plug in and use the laptop's performance mode.** On battery the GPU runs far below full speed. The tool records the power source and warns if any part of the run was on battery.
- **Power-saving stretches are reported, not mistaken for throttling.** In one run on the RTX 5050 test laptop, the GPU stayed at about 1.4 GHz and 17 W for the first 19 s of full load before jumping to 2.8 GHz and 54 W, with no power or temperature limit reported. Plugged in, it ran at full speed from the first second, and PCIe transfers were 65% faster.
- **No fan readings.** Laptop fans are run by the laptop itself, so NVML reports no GPU fans.
- **"Reliability limit" at full load is the usual boost ceiling.** Newer drivers (R615+) report it when NVIDIA's reliability policy caps the clock. It is separate from the heat and power limits: the RTX 5050 test laptop showed it for the whole heat test at a steady 2820 MHz, with 55 W of a 100 W limit and 71 °C.

## Proving the detectors work

A checker that never fails proves nothing, so the failure paths can be triggered on demand:

```bat
:: Plant 25 single-bit flips in VRAM after a pattern is written. The VRAM check must report exactly 25.
build\gpu-checkup.exe --inject-vram-errors 25 --soak 0

:: Lower the power limit (admin prompt), check it is flagged, then restore it.
nvidia-smi -pl 120
build\gpu-checkup.exe --skip vram,soak
nvidia-smi -pl <default watts>
```

Without a GPU, the simulator runs the whole pipeline. It uses the same per-element test code on the CPU, with synthetic telemetry, and can simulate faults:

```bash
gpu-checkup --simulate --sim-faults thermal,pcie,compute --soak 60
gpu-checkup --simulate --sim-faults laptop,battery,powersave --soak 45
```

Simulated faults: `compute`, `tensor`, `thermal`, `pcie`, `power`, `fake` (a card that claims to be a bigger model), `hotspot` (a cooler with poor contact), and the laptop cases `laptop`, `battery`, `powersave`.

## How it is built

- **Shared kernel logic.** The pattern generators, verification step, error logging and exact-arithmetic tests live in `src/kernels_common.h` as `__host__ __device__` functions. The CUDA kernels are thin grid-stride wrappers around them, and the simulator and unit tests run the exact same functions on the CPU. That way the detection logic is tested on any machine.
- **TDR-safe kernels.** On Windows, a GPU that drives a display is reset if one kernel runs about 2 s. Every launch here is milliseconds long: VRAM work is chunked, and the FMA kernels calibrate their iteration count to a ~25-30 ms target, and the heat-test kernel stops each launch at 30 ms by the GPU's own timer, with a cycle-count limit in case that timer misbehaves.
- **NVML loaded at run time.** `nvml.dll` is loaded from System32 only (never the current folder), with fallbacks for renamed entry points. There is no link-time dependency, and the tool degrades gracefully when NVML is missing.
- **Sticky-error handling.** After a CUDA error the backend checks whether the context survived. If it did not, the remaining GPU tests are skipped instead of producing errors that pile on each other.
- **Report.** A single self-contained HTML file with no external assets. The header shows a drawing of a graphics card whose two fans spin at a speed set by the heat-test peak temperature, with a light in the verdict's color. The drawing is CSS-only (it works without JavaScript and stops for reduced-motion settings); its SVG sources are in `tools/report-art/`. The report has light and dark themes, synced hover crosshairs and keyboard navigation on the heat-test charts, and a data table with every sample. The same data is written as JSON for scripts.

```
src/
  kernels_common.h   per-element test logic shared by GPU, simulator and tests
  backend_cuda.cu    CUDA kernels + backend (VRAM, exactness, bandwidth, PCIe, FP32, heat)
  backend_sim.cpp    CPU simulator backend (--simulate)
  gpu_db.cpp         GeForce models and their genuine configurations (card identity check)
  compare.cpp        --compare: reads an earlier JSON report and works out what changed
  json.cpp           small JSON reader for --compare (no dependencies)
  telemetry_nvml.cpp NVML, loaded at run time
  nvapi_thermal.cpp  hot spot and memory junction temperature (Windows NVAPI)
  eventlog.cpp       Windows event log scan (nvlddmkm, TDR)
  checks.cpp         the test runner: runs each test in order and builds the report
  checks_device.cpp  card details, identity, power limit, error counters, driver history, power source
  checks_perf.cpp    PCIe, memory bandwidth, FP32 throughput and exact-result checks
  checks_vram.cpp    VRAM test plan and verdict
  checks_heat.cpp    heat-test summary and verdict
  checks_common.cpp  shared helpers and the overall verdict
  report.cpp         console, JSON and HTML output
tests/test_core.cpp  unit tests (no GPU needed)
tools/               clang type checks of the CUDA and Windows code, and a fake NVIDIA driver for the NVAPI reader
tools/report-art/    SVG sources of the report's GPU drawing, and the script that embeds them
```

Development checks that run without a GPU or Windows:
- `ctest` runs the unit tests, which are also clean under ASan/UBSan.
- `tools/check_cuda_syntax.sh` type-checks `backend_cuda.cu` in clang's CUDA mode, covering both the device and host passes.
- `tools/check_windows_syntax.sh` type-checks the Windows-only code (console, NVML loading, event log, NVAPI sensors).
- `tools/check_nvapi_reader.sh` runs the Windows hot-spot reader against a fake NVIDIA driver, with sanitizers: each GPU generation's sensor layout, old and new driver structure versions, picking the right GPU of two, sensors that read 0 until the GPU wakes, out-of-range values, and a missing driver.

These scripts use stand-in headers in `tools/`.

## Limits

- A pass means these tests found no faults on this run. It is not a guarantee. Intermittent faults can hide; `--full` and repeat runs help.
- The VRAM test can only use memory that nothing else is using, and it keeps 10% of that free so Windows does not run short (`--vram-pct`, up to 98). Expect roughly 75-90% of the total: 6.0-6.2 of 7.9 GB on the RTX 5050 test laptop. GPUs spread memory across all their chips, so every chip is still covered. The report shows how much was in use and how much was kept free.
- GeForce cards do not report ECC or retired pages, so those checks are skipped there.
- The hot spot is read on Windows only, and not on RTX 50 GPUs, where NVIDIA hides it. The memory junction temperature is only reported by GDDR6X and GDDR7 cards. See [Hot spot](#hot-spot-the-hottest-point-on-the-chip).
- The heat test runs a game-like load (tensor cores, FP32 and memory at once). Power-virus tools (FurMark, OCCT) can pull more power, and on a laptop a game also heats the shared cooler through the CPU, which this test leaves almost idle.
- Driver event-log entries cover the whole PC and can come from software problems, so history only warns.

## Validation status

- [x] Unit tests, sanitizer runs and the simulator pass on Linux, on every push and pull request ([CI](https://github.com/Yashvardhan0505/gpu-checkup/actions/workflows/ci.yml)), which also builds the Windows `.exe` with the CUDA Toolkit and MSVC.
- [x] `backend_cuda.cu` type-checks in clang CUDA mode for sm_75 and sm_86, and the Windows-only code type-checks against SDK stand-ins.
- [x] Built with nvcc 13.5 + MSVC 17.14 (Build Tools for Visual Studio 2022) on Windows 11, first try, and run on a real GPU.
- [x] Fault injection on real hardware: 25 bit flips planted, 25 errors reported, none missed or extra.
- [ ] Desktop cards and more GPU generations.
- [x] 0.2.1 on real hardware (RTX 5050 Laptop GPU, driver 621.47): card identity, memory temperature, `--compare` and the game-like heat test (97 W of 100 W, 81 °C).
- [ ] Hot-spot reading on RTX 20, 30 and 40 cards (RTX 50 does not report it).

**Tested it on your GPU?** Please [share your results](https://github.com/Yashvardhan0505/gpu-checkup/issues/new?template=test-results.yml): every new GPU confirms the identity table, the hot-spot reading and the heat test on more hardware.

Reports for this row are in [`docs/real/`](docs/real/).

| GPU | Driver | Bandwidth (of spec) | FP32 per-clock | Heat peak | Exactness | Fault injection 25/25 |
|---|---|---|---|---|---|---|
| RTX 5050 Laptop GPU (sm_120, 20 SMs, 128-bit) | 621.24 | 307 of 384 GB/s (80%) | 97% (14.04 TFLOPS at 2820 MHz) | 71 °C at 55 W | 6.0 GB VRAM (6.6 GB at `--vram-pct 95`), FP32 and tensor cores on all 20 SMs: no errors | 25 of 25 caught |

## Changelog

**0.2.2** — security and polish:
- `--compare` strips control characters from the text it reads out of the earlier report before printing it. A crafted report could otherwise send terminal escape sequences (change the window title, clear the screen, fake console output). The HTML report already escaped this text; a test now feeds a hostile report through both, and a fuzz run of 60,000 corrupted reports found no crash under ASan/UBSan.
- `--compare`: when the two heat tests ran for very different lengths, their temperatures, power, clocks and fan speeds are shown as changed, not better or worse (a 6-second test is not "cooler" than a 60-second one).
- CI on every push and pull request: unit tests (also under sanitizers), clang checks of the CUDA and Windows code, a simulated checkup, strict warnings, and the Windows `.exe` built with the CUDA Toolkit and MSVC. Every action is pinned to a commit, and the workflow has read-only access.
- `checks.cpp` split into one file per area; README download section and "Where it fits"; a form for sharing results from other GPUs.

**0.2.1** — a heat test that loads the GPU like a game:
- The heat test now keeps the tensor cores, FP32 units and memory busy at the same time, in one kernel whose warps split the three jobs, so it draws close to the GPU's power limit like a demanding game. The old load ran FP32 arithmetic and then a memory copy, one after the other: a real RTX 5050 Laptop drew 56 W of its 100 W limit for 10 minutes and levelled off at 72 °C. GPUs older than Turing, without tensor cores, run FP32 and memory. The hot correctness checks and the safety stop are unchanged.
- `--heat-load light` runs the old load, to compare with reports from 0.2.0 and older. `--compare` notes when two heat tests used different loads, and their temperatures, power, clocks and fan speeds are then shown as changed, not better or worse.
- When the heavy load leaves a GPU well below its power limit because it is already at its top boost clock, the report says so.
- On a real RTX 5050 Laptop the heavy load drew 97 W of the 100 W limit (the old load: 55 W) and peaked at 81 °C instead of 71 °C, with no throttling.
- `--compare` no longer calls a laptop's PCIe speed better or worse: it measured 17.4 to 27.1 GB/s in the same mode within an hour. A change is shown, with a note; the PCIe check still warns when transfers are too slow for the link.

**0.2.0** — is it the card it claims to be, and what changed since last time:
- New **Card identity** check. The chip's architecture, SM count, memory bus and VRAM are compared with a table of GeForce GTX 10 to RTX 50 desktop and laptop models. A chip from another generation, or with far fewer SMs than any version of the model, fails: that is what a renamed (VBIOS-flashed) fake looks like. Other mismatches, and desktop memory rated well below the reference card, are warnings.
- New `--compare FILE`: compares this run with an earlier JSON report (0.1.x reports included) and lists what got better or worse beyond normal run-to-run variation, plus checks whose result changed. It notes when the runs differ in GPU, mode, heat-test length or starting temperature or GPU power limit, or were stopped early, and leaves out VRAM errors planted with `--inject-vram-errors`. Shown in the console, as a before/after table in the HTML report and as `comparison` in the JSON.
- New **hot spot** reading in the heat test: the hottest point on the chip, plus the memory junction temperature on GDDR6X and GDDR7 cards, read through NVAPI on Windows. The heat test warns when the hot spot runs more than 25 °C above the GPU temperature (dried paste or a badly seated cooler), or when the hot spot or memory reaches 100 °C, and stops if the hot spot reaches 110 °C. Both are drawn on the temperature chart and tracked by `--compare`. RTX 50 GPUs do not expose the hot spot; the report says so. `hotspot` simulator fault.
- The driver error history is scanned after the speed tests instead of before them, so querying the Windows event log cannot get in the way of the measurements.
- PCIe test: a full second of warm-up transfers before measuring (one copy each way was not enough for laptops waking from power saving), best of five runs per direction instead of three, and every run listed in the report, with a note when they vary widely. On a laptop, slow transfers on a healthy link now come with advice on the GPU mode: in Hybrid (Optimus) mode an RTX 5050 Laptop moved 9.5 GB/s, and 25.3 GB/s in dGPU mode. The note says when the GPU was not driving the screen (Hybrid mode). A warning no longer says "normal for a laptop" in the same line. `--compare` allows 30% for laptop PCIe speed (it ranged from 18.8 to 27.1 GB/s in the same mode within minutes), so normal swings are not called worse.
- `--compare` records where the heat test started: when one run starts from a much warmer GPU, a peak that moved no further than the start is shown as changed, not worse, with a note.
- The JSON report has a `metrics` object for each check with its numbers (GB/s, TFLOPS, °C, error counts), for scripts and for `--compare`.
- Simulator: each run varies a little, like a real card (room temperature, boost clock, memory and PCIe speed), so comparisons look like real ones; `--seed` makes a run repeatable. `fake` fault; the simulated GPU is now called "Simulated GeForce RTX 3060" so it matches the model table. New sample report of a fake card.

**0.1.4** — fixes from reviewing a real report:
- The counts under the verdict no longer call an INFO check "skipped".
- The memory-bandwidth test runs for about 0.4 s instead of 35 ms, so the memory clock under load is reported again (it went missing in 0.1.1).
- PCIe speed is the best of three runs per direction, so one slow moment does not set the result.
- NVIDIA's newer clock-limit reasons are named: `0x400` is the reliability limit (the usual boost ceiling) and `0x200` the board limit. The heat test reports time at the reliability limit.
- The heat-test data table and chart tooltips show tenths of a second, so samples 0.5 s apart no longer share a time.
- Report files are named by the start time, matching the report header.
- New report design: a drawing of the GPU in the header with two spinning fans (faster after a hotter heat test) and a light in the verdict's color, a single strip of key numbers, and DIN-style headings and numbers (Bahnschrift on Windows). Only the report's look changed; the tests did not.

**0.1.3** — laptop reports call the driver's x16 figure the chip's maximum instead of "this slot".

**0.1.2** — the VRAM check shows how much memory was already in use and how much was kept free, and explains partial coverage. Real-hardware results added to the validation table.

**0.1.1** — fixes from the first run on real hardware (RTX 5050 Laptop GPU):
- PCIe: x8 on a chip that reports x16 is no longer a warning. Laptops and many x60-class cards are wired with 8 lanes. Laptop-specific advice when the link generation is low.
- FP32 throughput: fixed a per-clock efficiency above 100% (121% on the RTX 5050). The SM clock was averaged over samples taken before the kernel ramped up. It is now the median clock during the timed launches, after a warm-up. Memory bandwidth uses the median memory clock under load the same way.
- Laptop power limits are reported as the maker's power range instead of "raised (overclocking)".
- Heat test: detects and reports power-saving stretches (busy GPU, low clocks, no limit reported).
- New *Power source* check for laptops.
- Clock-event reason bits the tool does not decode are shown as `other (0x…)` instead of `none`.
- No more "Fans: 0" on laptops.
- Simulator: `laptop`, `battery` and `powersave` faults.

**0.1.0** — first release.

## License

MIT
