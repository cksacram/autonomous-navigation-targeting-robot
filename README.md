# Autonomous Navigation and Targeting Robot

PIC32-based autonomous robot combining event-driven firmware, custom sensing electronics, encoder-corrected differential drive, and a dual-flywheel launcher.

> **Mechatronics project at UCSC:** Developed the embedded firmware and built and integrated robot electronics and hardware, including the custom IR beacon detector, analog filter, sensor suite, drivetrain, and launcher system.

## Demo

<p align="center">
  <img src="assets/images/robot-complete.jpg" alt="Fully assembled autonomous navigation and targeting robot" width="650">
</p>

*Fully assembled robot showing the stacked drivetrain, electronics, flywheel, and hopper layers; front-facing proximity sensors; launcher barrel; and onboard beacon hardware.*

## Challenge

The robot had to operate without human input on a 4 ft × 8 ft field. Starting from a random orientation, it needed to complete its mission within two minutes while:

- remaining inside a black-tape boundary;
- navigating from the starting area to a valid shooting zone;
- detecting and recovering from obstacle collisions;
- locating a 2 kHz infrared beacon mounted on an opposing robot;
- estimating target distance with LiDAR; and
- launching ping-pong balls at the target.

The complete robot traversed the field in under 45 seconds. The launcher achieved a range greater than 20 ft during testing, and the custom beacon detector identified the 2 kHz target at distances of 20+ ft.

## System design

The robot used a compact pentagonal chassis with a broad front edge for tape sensing and a narrower rear profile for maneuverability. Its four removable layers separated the drivetrain, electronics, launcher, and hopper, making hardware changes and debugging easier.

- **Drivetrain:** two encoded DC gearmotors, two rollerblade wheels, and a front skeg for differential-drive motion.
- **Electronics:** PIC32/Uno32 controller, motor drivers, sensor interfaces, custom beacon receiver, and UART-connected LiDAR.
- **Launcher:** two counter-rotating horizontal flywheels launching at approximately 25 degrees.
- **Ball feed:** motor-driven revolving agitator with bevel gears feeding balls from the hopper into the flywheels.
- **Sensor suite:** five tape sensors, seven physical proximity sensors grouped into five logical channels, two quadrature encoders, LiDAR, and a custom IR beacon detector.

### Drivetrain and electronics layer

<p align="center">
  <img src="assets/images/drivetrain-electronics-layer.png" alt="PIC32 controller, motor drivers, sensor wiring, and lower drivetrain layer" width="650">
</p>

*PIC32 controller, motor drivers, sensor wiring, and perimeter-mounted sensors above the drivetrain layer.*

### Drivetrain CAD

<p align="center">
  <img src="assets/images/drivetrain-cad.png" alt="CAD side view of the layered drivetrain and wheel placement" width="650">
</p>

*Wheel placement near the center of the chassis supports centered differential-drive turns.*

### Hopper and agitator

<p align="center">
  <img src="assets/images/hopper-agitator-cad.png" alt="CAD model of the revolving-door hopper agitator" width="450">
</p>

*Revolving-door agitator geometry used to meter balls into the flywheel barrel.*

<p align="center">
  <img src="assets/images/hopper-assembly.png" alt="Physical hopper and upper robot layers" width="450">
</p>

*Removable upper layer holding the ball supply above the launcher mechanism.*

## Firmware architecture

The firmware is written in C around an event-driven hierarchical state machine (HSM). `RobotHSM` acts as a two-state dispatcher coordinating two self-contained mission phases:

1. **FIND_ISZ** - acquire the beacon, capture target range, navigate to the shooting zone, follow field boundaries, and recover from obstacles.
2. **ATTACK** - brake, sweep toward the beacon, select a LiDAR-calibrated flywheel command, and fire repeatedly.

The navigation phase passes the measured LiDAR distance and arrival-wall direction to the attack phase in a packed 16-bit event parameter. This preserves separation between the two sub-HSMs without shared mission globals.

### Navigation sequence

```text
ALIGN -> DRIVE_TO_TAPE -> SQUARE_TO_TAPE -> FOLLOW_FRONT_TAPE
      -> TURN_CORNER -> FOLLOW_RIGHT_TAPE/FOLLOW_LEFT_TAPE -> ARRIVED_ISZ
```

Tape following uses differential steering and edge transitions rather than open-loop timing. When a proximity sensor detects an obstacle, the HSM temporarily branches into a recovery path:

```text
OBS_TURN -> OBS_DRIVE -> OBS_CORRECT -> OBS_CLEAR -> OBS_REALIGN
```

The robot reverses to create clearance, performs an encoder-measured 90-degree turn, crosses the field, corrects at the center tape if necessary, re-squares on the opposite boundary, and resumes navigation from the other wall.

### Attack sequence

```text
BRAKE -> ALIGN -> SHOOT
```

After a 200 ms dynamic-braking period, the robot rotates toward the expected beacon direction based on its arrival wall. Once beacon detection is debounced, the launcher spins up at 80% duty cycle for two seconds, transitions to a distance-calibrated PWM value, settles for three seconds, and pulses the agitator for 450 ms. The pulse-pause sequence repeats to feed additional balls while allowing the flywheels to recover speed.

Key modules include:

- `RobotHSM.c` - top-level mission sequencing;
- `FindISZSubHSM.c` - navigation to the initial shooting zone;
- `AdvanceSubHSM.c` and `AlignSubHSM.c` - field advancement and alignment behaviors;
- `AttackSubHSM.c` - beacon alignment and distance-aware firing sequence;
- `SensorEventChecker.c` - conversion of raw sensor changes into framework events;
- `LidarService.c` - asynchronous LiDAR acquisition and filtering;
- `drivetrain.c` - differential-drive motor control and encoder feedback;
- `shooter.c` - flywheel and agitator control; and
- `RobotLog.c` - serial diagnostics for bring-up and field testing.

### Start with the main code

For a quick code review, begin with these files:

1. [`RobotHSM.c`](Autonomous_Robot_Firmware.X/RobotHSM.c) - top-level transition between navigation and attack.
2. [`FindISZSubHSM.c`](Autonomous_Robot_Firmware.X/FindISZSubHSM.c) - autonomous navigation to the initial shooting zone.
3. [`AttackSubHSM.c`](Autonomous_Robot_Firmware.X/AttackSubHSM.c) - beacon alignment, range-based launcher calibration, and firing.
4. [`SensorEventChecker.c`](Autonomous_Robot_Firmware.X/SensorEventChecker.c) - tape, proximity, encoder, LiDAR, and beacon event generation.
5. [`LidarService.c`](Autonomous_Robot_Firmware.X/LidarService.c) - LiDAR sampling and event integration.
6. [`drivetrain.c`](Autonomous_Robot_Firmware.X/drivetrain.c) and [`shooter.c`](Autonomous_Robot_Firmware.X/shooter.c) - actuator control.

## Sensing and control

| Subsystem | Role |
| --- | --- |
| LiDAR | UART range measurement, target validation, and launcher calibration |
| Two quadrature encoders | Distance, turn feedback, and left/right motor synchronization |
| Five tape sensors | Boundary detection, squaring, corner detection, and line following |
| Seven proximity sensors | Collision detection across five logical sensing zones |
| Custom 2 kHz IR detector | Target-beacon acquisition and angular alignment |
| PWM motor control | Differential drive, launcher flywheel, and ball agitator |

### Beacon detector

The analog beacon receiver was designed to isolate the opponent's 2 kHz IR signal while rejecting 1.5 kHz and 2.5 kHz obstacle beacons. It uses three cascaded second-order multiple-feedback band-pass stages to form a sixth-order Chebyshev response around 2 kHz. Gain stages before and after the filter raise weak long-range signals above the noise floor, while physical shielding reduces ambient-light interference.

<p align="center">
  <img src="assets/images/beacon-filter-schematic.png" alt="Three cascaded second-order multiple-feedback stages forming the sixth-order beacon filter" width="750">
</p>

*Beacon receiver filter topology: three cascaded second-order multiple-feedback band-pass stages centered around the 2 kHz target frequency.*

A peak detector converts the filtered waveform into a slowly varying voltage connected directly to the PIC32 ADC. Firmware smooths the result by selecting the maximum reading over a 200-sample window, applies separate detection and clearing thresholds for hysteresis, and debounces state changes before posting beacon events. This software-adjustable approach provided more flexibility than a fixed comparator threshold.

### Encoder feedback

Straight drives and turns use encoder targets instead of timers. Each framework tick compares the left and right wheel counts and applies a bounded proportional correction that boosts the lagging wheel from a 50% base duty cycle toward an 80% limit. When either wheel reaches the target, the controller dynamically brakes both motors and posts an `ENCODER_EVENT`. Continuous correction kept the wheels within a small number of ticks of each other for more repeatable motion.

## Hardware and tools

- PIC32MX320F128H microcontroller on a chipKIT Uno32-compatible platform
- Microchip MPLAB X IDE and XC32 compiler
- Differential-drive DC motors with quadrature encoders
- UART LiDAR range sensor
- Five tape sensors and seven short-range IR proximity sensors
- Custom 2 kHz infrared beacon receiver with sixth-order analog filtering
- Dual-flywheel launcher and motor-driven hopper agitator
- Event-driven service framework

## Repository layout

```text
Autonomous_Robot_Firmware.X/  Main MPLAB X project and robot-specific firmware
LiDAR_Testing.X/               Standalone LiDAR bring-up project
include/                       Framework, board-support, and device headers
src/                           Event framework, board-support, and sensor drivers
templates/                     Event-framework templates
scripts/                       Development and state-machine utilities
mission_spec.txt               Firmware mission behavior and event contract
```

The Word documents in the repository preserve design artifacts for the mission HSM and hardware pinout. Generated binaries, IDE-private settings, and local assistant configuration are intentionally excluded.

## Building

1. Install MPLAB X IDE, the XC32 toolchain, and the Microchip PIC32MX device family pack.
2. Open `Autonomous_Robot_Firmware.X` in MPLAB X.
3. Select the `Mission` configuration.
4. Build and program a PIC32MX320F128H target.

The firmware depends on the original robot electronics and sensor wiring. The MPLAB project was developed on Windows; generated makefiles may contain machine-specific paths and can be regenerated by MPLAB X.

## Engineering highlights

- Decomposed navigation and targeting into testable hierarchical state machines.
- Converted raw sensor transitions into typed, parameterized events instead of using blocking control loops.
- Packed LiDAR range and wall-side context into a single framework event for a clean phase handoff.
- Implemented timer cleanup on state exit to prevent stale timeouts from affecting later states.
- Added proportional encoder synchronization for accurate turns and straight-line travel.
- Calibrated launcher PWM for target ranges from 8 to 14 ft using LiDAR measurements.
- Designed and tuned a sixth-order 2 kHz Chebyshev receiver with gain, peak detection, and ADC filtering.
- Added serial event/state logging to accelerate hardware-in-the-loop debugging.
- Maintained safe boundary and collision-recovery behaviors throughout the mission.
