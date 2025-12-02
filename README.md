# PowerLinkESP Duo Plus

**⚠️ DEVELOPMENT BRANCH - USE AT YOUR OWN RISK ⚠️**

Enhanced dual power supply controller firmware for ESP8266/ESP32 with web dashboard, battery charging, and advanced monitoring capabilities.

**Fork of [PowerLinkESP](https://github.com/dobrishinov/PowerLinkESP) by dobrishinov**

## ⚠️ Important Testing Status

**Only the following hardware has been tested:**
- **Model**: Nice-Power NC1-SPPS-D3010-Black (32V 10A Dual Supply)
- **Configuration**: Two independent supplies (parallel mode NOT tested)
- **Battery Charging**: Briefly tested with basic CC/CV settings

**See [TESTING_STATUS.md](TESTING_STATUS.md) for detailed testing information and limitations.**

## Features

- **Dual PSU Control**: Monitor and control two power supply units simultaneously
- **Web Dashboard**: Real-time monitoring with charts and controls
- **WiFi Configuration**: Easy setup via captive portal with WiFi preservation options
- **Battery Charging**: Automated CC/CV charging with safety cutoffs
- **Data Logging**: CSV export of voltage, current, and power data
- **Serial Configuration**: Flexible UART/Software Serial with pin configuration
- **OTA Updates**: Over-the-air firmware updates via WiFi
- **Time Synchronization**: NTP with configurable timezone support

## Serial Configuration

The system supports both hardware UART and software serial communication:

### Hardware UART (Recommended)
- Uses ESP32's dedicated Serial1 peripheral
- Better performance and reliability
- Less CPU overhead
- Configurable GPIO pins

### Software Serial
- Flexible GPIO pin assignment
- Compatible with ESP8266 and ESP32
- May have timing limitations at high baud rates

### Default Pin Configuration (XIAO ESP32S3)
- **RX Pin**: GPIO 7 (D5)
- **TX Pin**: GPIO 6 (D4)
- **Baud Rate**: 9600
- **Format**: 8N1

### Configuration Options
- Serial type: Hardware or Software
- Baud rates: 9600, 19200, 38400, 57600, 115200
- Data formats: 8N1, 8N2, 8E1, 8O1, 7N1, 7E1, etc.
- Custom GPIO pin assignment

Configure via the web interface at `/config` or using the WiFi setup portal.

## Hardware Support

### Tested Platforms
- **ESP32-S3** (XIAO ESP32S3) - Primary target
- **ESP8266** (D1 Mini) - Legacy support
- **ESP32** (DevKit) - General ESP32 boards

### Pin Mapping (XIAO ESP32S3)
- D0/A0: GPIO 2
- D1/A1: GPIO 3  
- D2/A2: GPIO 4
- D3/A3: GPIO 5
- D4/A4: GPIO 6 (Default TX)
- D5/A5: GPIO 7 (Default RX)
- D6/A6: GPIO 21
- D7/A7: GPIO 20
- D8/A8: GPIO 8
- D9/A9: GPIO 9
- D10/A10: GPIO 43

**Note**: Avoid using GPIO 43/44 (USB Serial), GPIO 21/20 (SPI), and GPIO 8/9 (SD card on Sense version).

## Quick Start

1. **Flash Firmware**: Upload using PlatformIO or Arduino IDE
2. **WiFi Setup**: Connect to "PowerLinkConfig" AP (password: 12345678)
3. **Configure Network**: Select your WiFi and configure timezone
4. **Serial Setup**: Go to `/config` to configure PSU serial interface
5. **Connect PSUs**: Wire your power supplies to the configured pins
6. **Monitor**: Access the web dashboard at the device IP

## Web Interface

- **Dashboard** (`/`): Real-time PSU monitoring with charts
- **Configuration** (`/config`): System settings and serial configuration  
- **Logs** (`/logs`): Debug information and system logs
- **API Endpoints**: RESTful API for external integration

## Building

```bash
# Using PlatformIO
pio run --environment esp32s3

# Using Arduino IDE
# Install required libraries and compile for ESP32-S3
```

## API Endpoints

### Serial Configuration
- `GET /get-serial-config` - Get current serial configuration
- `POST /set-serial-config` - Update serial configuration

### PSU Control
- `GET /data` - Get PSU readings and status
- `POST /setpsu1voltage` - Set PSU1 voltage
- `POST /setpsu1current` - Set PSU1 current
- `POST /turnpsu1on` - Turn PSU1 on
- `POST /turnpsu1off` - Turn PSU1 off

### System
- `GET /logs` - Get debug logs
- `POST /ota` - Enable OTA mode
- `GET /wifi-reset` - Reset WiFi settings

## Development Status

This is an active development branch. The core functionality is working, but:

- ⚠️ **Web interface needs significant improvements** (functional but rough)
- ⚠️ **Only dual PSU Nice-Power model tested** (single PSU expected to work but untested)
- ⚠️ **Other power supply protocols untested** (templates exist but need validation)
- 🔮 **Modbus protocol support planned** (vendor documentation available, implementation needed)

See [FUTURE_PLANS.md](FUTURE_PLANS.md) for planned features and [TESTING_STATUS.md](TESTING_STATUS.md) for testing details.

## Contributing

Contributions are welcome! Areas where help is especially needed:

1. **Modbus Implementation**: Vendor has provided Modbus protocol docs, but maintainer has no Modbus experience
2. **Protocol Testing**: Testing with other power supply models
3. **Web Interface**: UI/UX improvements
4. **Documentation**: User guides, troubleshooting, etc.

### Contributing Process

1. Fork the repository
2. Create a feature branch
3. Make your changes
4. Test thoroughly (especially if adding new hardware support)
5. Update documentation as needed
6. Submit a pull request

## Related Projects

- Original project: [PowerLinkESP](https://github.com/dobrishinov/PowerLinkESP) by dobrishinov
- This fork adds dual PSU support, battery charging, enhanced serial configuration, and more

## License

See LICENSE file for details. This project is licensed under GPL-3.0.
