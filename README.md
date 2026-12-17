# Hypervisor-Based Automotive Fault Resilience

### Mixed-Criticality Workload Isolation, Fault Detection & Recovery using QNX Hypervisor 8.0

<p align="center">
<strong>One Processor. Isolated Workloads. Resilient Critical Operations.</strong>
</p>

<p align="center">
<a href="https://www.youtube.com/watch?v=KSH7Vy282XI">
<img src="https://img.shields.io/badge/▶️_WATCH_PROJECT_DEMO-FF0000?style=for-the-badge&logo=youtube&logoColor=white" alt="Watch Project Demo">
</a>
<img src="https://img.shields.io/badge/QNX-Hypervisor_8.0-red?style=for-the-badge" alt="QNX Hypervisor 8.0">
<img src="https://img.shields.io/badge/Platform-Raspberry_Pi_4-C51A4A?style=for-the-badge&logo=raspberrypi&logoColor=white" alt="Raspberry Pi 4">
<img src="https://img.shields.io/badge/Language-C-blue?style=for-the-badge&logo=c" alt="C Language">
<img src="https://img.shields.io/badge/Domain-Automotive%20Systems-222222?style=for-the-badge" alt="Automotive Systems">
</p>

---

## Overview

Modern automotive platforms increasingly consolidate multiple vehicle functions onto shared computing hardware. Instrument clusters, infotainment systems, and other workloads may operate on the same physical processor, creating a challenge: *how can critical vehicle functions remain operational when a non-critical workload fails?*

*Hypervisor-Based Automotive Fault Resilience* demonstrates a mixed-criticality architecture using QNX Hypervisor 8.0 on a Raspberry Pi 4 Model B.

The system runs a QNX host alongside an isolated QNX guest workload. The host maintains the instrument-cluster interface and monitors the guest through periodic UDP heartbeat messages. When the guest stops responding, the host detects the failure, marks the infotainment interface as failed, and keeps the instrument-cluster display running.

The project demonstrates workload isolation, heartbeat-based fault detection, and recovery in a physical embedded hardware environment.

![System Architecture](docs/architecture.png)

## Project Demonstration

*Watch the complete project demonstration:*

[▶️ Watch Hypervisor-Based Automotive Fault Resilience on YouTube](https://www.youtube.com/watch?v=KSH7Vy282XI)

The demonstration covers:

* QNX Hypervisor 8.0 booting on Raspberry Pi 4.
* Automatic startup of the host application and guest workload.
* Live instrument-cluster visualization.
* Guest heartbeat communication.
* Infotainment failure detection.
* Instrument-cluster continuity during guest failure.
* Recovery after restarting the guest.

## System Architecture

The implementation is organized around three major elements:

1. **QNX Host:** Runs the instrument-cluster application, vehicle telemetry simulator, graphics service, and hypervisor management.
2. **QNX Guest 2:** Runs the isolated infotainment-side workload and sends periodic heartbeat messages to the host.
3. **Fault Management:** Monitors heartbeat availability and updates the host-rendered interface when the guest becomes unresponsive.

### Architecture Diagram

mermaid
flowchart LR
subgraph HW["Raspberry Pi 4 Model B"]
subgraph HOST["QNX Host - QNX SDP 8.0"]
SCREEN["QNX Screen"]
CLUSTER["cluster_ui"]
VEHICLE["vehicle_sim"]
MONITOR["Heartbeat Monitoring"]
STATE["Infotainment State"]

        VEHICLE -->|"Speed / RPM"| CLUSTER
        MONITOR --> STATE
        STATE --> CLUSTER
        SCREEN --> CLUSTER
    end

    subgraph HYP["QNX Hypervisor 8.0"]
        QVM["QVM - Virtual Machine"]
        subgraph GUEST["QNX Guest 2 - Infotainment Workload"]
            HEARTBEAT["Heartbeat Sender"]
        end
        QVM --> HEARTBEAT
    end
end

HEARTBEAT -->|"UDP :5001 - Heartbeat"| MONITOR
VEHICLE -->|"UDP :5000 - Telemetry"| CLUSTER
CLUSTER --> DISPLAY["Host-Rendered Dashboard"]

*Implementation note:* Both dashboard panels are rendered by the host application. Guest 2 supplies the heartbeat signal used to represent the availability of the isolated infotainment workload. The current demonstration does not run a separate Guest 1.

## How It Works

### 1. Host and Guest Initialization

The Raspberry Pi 4 boots into a QNX Hypervisor 8.0 environment. The host starts the QNX Screen graphics service, the custom dashboard application, the vehicle telemetry simulator, and the QNX Guest 2 virtual machine.

Startup scripts automate the demonstration after boot.

### 2. Instrument-Cluster Operation

The host runs the custom C application, `cluster_ui`, which displays:

* Vehicle speed.
* Engine RPM.
* Instrument-cluster indicators.
* Infotainment status.
* Guest availability and failure information.

Vehicle telemetry is supplied by the host-side `vehicle_sim` application.

### 3. Heartbeat Communication

Guest 2 periodically sends a heartbeat message to the host over UDP.

| Parameter | Implementation |
|---|---|
| Protocol | UDP |
| Heartbeat port | 5001 |
| Message | `H\n` |
| Transmission interval | Approximately 1 second |
| Timeout threshold | 2.5 seconds |

The host monitors incoming heartbeat messages to determine whether the guest is responding.

### 4. Fault Detection and Response

When the host does not receive a heartbeat within the configured timeout:

* The host identifies Guest 2 as unresponsive.
* The infotainment panel is marked *FAILED*.
* The infotainment display is frozen in its failure state.
* The instrument-cluster display continues updating independently of the guest heartbeat.

### 5. Recovery

When Guest 2 is restarted and heartbeat communication resumes, the host recognizes the guest as responsive and restores the infotainment panel to its live state.

## Key Features

| Feature | Description |
|---|---|
| Workload Isolation | Separates the host and guest execution environments through QNX Hypervisor 8.0. |
| Heartbeat Monitoring | Uses periodic UDP messages to monitor guest availability. |
| Fault Detection | Detects missing heartbeat messages using a configurable timeout. |
| Critical Display Continuity | Keeps the host-rendered instrument cluster operational during guest failure. |
| Failure Visualization | Displays a clear infotainment failure state. |
| Recovery | Restores the infotainment state after guest restart and heartbeat recovery. |
| Automatic Startup | Launches the demonstration components through startup scripts. |

## Technology Stack

| Technology | Purpose |
|---|---|
| QNX SDP 8.0 | Host operating system and development platform |
| QNX Hypervisor 8.0 | Virtualization and workload isolation |
| QNX Neutrino RTOS | Host and guest operating-system environment |
| Raspberry Pi 4 Model B | Physical ARM64 target platform |
| QNX Screen | Graphics and display management |
| Embedded C | Custom dashboard and application development |
| QNX `qcc` | Target application compilation |
| UDP Networking | Telemetry and heartbeat communication |
| QNX Momentics IDE | Target connection, debugging, and deployment |
| Shell Scripts | Boot-time initialization and application startup |

## Hardware Requirements

* Raspberry Pi 4 Model B.
* 64 GB microSD card used for the demonstration.
* HDMI display.
* Power supply suitable for Raspberry Pi 4.
* Development computer running Windows with WSL 2 Ubuntu 24.04.
* Network connection for target development and debugging.

## Software Requirements

* QNX Software Development Platform 8.0.
* QNX Hypervisor 8.0.
* QNX Raspberry Pi 4 BSP.
* QNX Hypervisor Guest BSP for ARM virtual machines.
* QNX Screen graphics components for Raspberry Pi 4.
* QNX Momentics IDE.
* QNX `qcc` compiler targeting `gcc_ntoaarch64le`.
* GNU Make build environment.

## Build and Run

### 1. Prepare the Development Environment

Install QNX SDP 8.0 through QNX Software Center.

Install the required components:

* QNX Hypervisor 8.0.
* Raspberry Pi 4 BSP.
* Hypervisor Guest BSP for ARM.
* Required QNX Screen graphics packages.

### 2. Configure the QNX Environment

On the Ubuntu development environment, initialize the QNX toolchain:

bash
source ~/qnx800/qnxsdp-env.sh


### 3. Build the Application

The custom dashboard application is written in C and compiled for the ARM64 QNX target using:

bash
qcc -V gcc_ntoaarch64le


The application links against the QNX Screen, socket, and math libraries.

### 4. Prepare the Target

* Prepare the Raspberry Pi 4 bootable microSD card.
* Deploy the QNX host image and guest image.
* Configure the virtual machine and networking.
* Deploy the application binaries and startup scripts.

### 5. Boot and Execute

After booting the Raspberry Pi 4, the startup scripts initialize the graphics service, launch the host applications, and start Guest 2.

The dashboard should display the instrument cluster and infotainment status.

*Note:* Exact build commands and image-generation steps depend on the installed BSP version and the repository files. Refer to the included build scripts and configuration files rather than assuming a generic command will work for every setup.

## Network Configuration

The demonstration uses virtual networking between the host and Guest 2.

| Component | Interface / Address | Purpose |
|---|---|---|
| Host | `vp1` – `192.168.21.1` | Guest-side virtual network |
| Guest 2 | `vtnet0` – `192.168.21.2` | Guest network interface |
| Host bridge | `bridge0` – `192.168.20.1` | Host bridge interface |
| UDP 5000 | Telemetry | Speed and RPM data |
| UDP 5001 | Heartbeat | Guest availability monitoring |
| UDP 5002 | Optional playlist control | Infotainment title and state updates |

## Validation and Testing

The following tests were performed during development:

| Test | Result |
|---|---|
| QNX host boot on Raspberry Pi 4 | Passed |
| Hypervisor guest startup | Passed |
| Dashboard rendering | Passed |
| Heartbeat communication | Passed |
| Guest heartbeat-loss detection | Passed |
| Instrument-cluster continuity during guest failure | Passed |
| Guest restart and heartbeat recovery | Passed |
| Cold-boot automatic startup | Passed |
| Guest CPU-load stress test | Passed |
| Malformed-packet logic test | Passed on PC-side logic |

### Observed Results

* The configured heartbeat timeout is 2.5 seconds.
* The dashboard indicates guest failure within approximately 3 seconds in the demonstrated setup.
* The instrument-cluster display continues operating while Guest 2 is unresponsive.
* The system recovers its infotainment status when the guest restarts and heartbeat messages resume.
* A cold-boot test confirmed automatic startup without requiring manual console commands.

The malformed-packet test was performed against PC-side application logic and should not be interpreted as a full hardware-target fuzzing result.

## Repository Structure

The repository can be organized around the following implementation components:

text
Hypervisor-Based-Automotive-Fault-Resilience/
│
├── README.md
│
├── apps/
│   ├── cluster_ui
│   └── vehicle_sim
│
├── guests/
│   └── qnx-guest-2/
│
├── scripts/
│   ├── board_startup.sh
│   └── demo_start.sh
│
├── configs/
│   ├── hypervisor/
│   └── graphics/
│
├── docs/
│   ├── architecture.png
│   └── demo-images/
│
└── LICENSE


The tree above describes the intended organization; retain only directories and files that are actually present in the published repository.

## Challenges and Engineering Work

Developing a hypervisor-based embedded system required integrating several components that had to operate together reliably.

Key engineering challenges included:

* Configuring the QNX Hypervisor host and guest environments.
* Bringing up the Raspberry Pi 4 graphics and QNX Screen stack.
* Establishing communication between the host and guest virtual network interfaces.
* Diagnosing guest networking and packet compatibility issues.
* Implementing heartbeat monitoring and timeout-based fault detection.
* Maintaining host-side dashboard responsiveness during guest stress.
* Automating the boot and application startup sequence.

These challenges were addressed through iterative testing on the physical Raspberry Pi 4 target.

## Limitations and Future Work

This project is a hardware-based demonstrator of hypervisor workload isolation and fault resilience. It is not a production automotive platform or a certified functional-safety implementation.

Future development directions include:

* Integrating real vehicle telemetry through hardware interfaces.
* Expanding the architecture to support additional guest operating systems.
* Exploring Linux-based infotainment workloads.
* Evaluating shared-memory and virtual-device communication.
* Implementing more extensive fault-injection scenarios.
* Conducting deeper resource-isolation and performance analysis.
* Evaluating the architecture against automotive functional-safety requirements.

## Why This Project Matters

Automotive computing platforms need to support increasingly complex workloads without allowing failures in non-critical functions to compromise essential vehicle operations.

This project explores how hypervisor-based isolation, heartbeat monitoring, and host-controlled recovery can contribute to more resilient embedded automotive architectures.

It provides a practical starting point for experimenting with mixed-criticality systems using QNX Hypervisor 8.0 on accessible ARM64 hardware.

## Acknowledgements

* QNX Software Systems for the QNX SDP 8.0 and QNX Hypervisor 8.0 development platform.
* Raspberry Pi Foundation for the Raspberry Pi 4 hardware platform.
* QNX Hypervisor documentation and getting-started resources.

## Disclaimer

This project is an educational and engineering demonstrator. It is not ISO 26262 certified, ASIL certified, or validated for deployment in a production vehicle. The instrument-cluster continuity demonstrated here is an application-level result on the prototype platform and does not establish production-grade automotive safety.

---

<p align="center">
  <strong>Built with QNX Hypervisor 8.0 · Raspberry Pi 4 · Embedded C</strong>
  <br>
  <em>Exploring resilient mixed-criticality automotive computing.</em>
</p>
