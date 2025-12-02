# Future Development Plans

## Planned Features

### Modbus Protocol Support
- **Status**: Planned but not yet implemented
- **Priority**: Medium
- **Notes**: 
  - Vendor has provided Modbus protocol documentation
  - Implementation requires Modbus library integration
  - Need to determine if Modbus will replace or complement existing UART protocol
  - Contributor assistance welcome - maintainer has no prior Modbus experience

### Web Interface Improvements
- **Status**: High priority
- **Current State**: Functional but needs significant UI/UX improvements
- **Planned Improvements**:
  - Modern, responsive design
  - Better mobile experience
  - Improved chart visualizations
  - Enhanced configuration interface
  - Better error handling and user feedback

### Additional Protocol Support
- **Status**: Templates exist, need testing
- **Protocols with Templates**:
  - Nice-Power Single PSU (expected to work)
  - Siglent (untested)
  - Rigol (untested)
  - Korad (untested)
  - Generic SCPI (untested)

### Enhanced Battery Charging
- **Status**: Basic functionality working, enhancements planned
- **Potential Improvements**:
  - More battery chemistry presets
  - Advanced charging profiles
  - Temperature monitoring integration
  - Safety enhancements

## Contributing

Contributions are welcome! Areas where help is especially needed:

1. **Modbus Implementation**: If you have Modbus experience, your help would be invaluable
2. **Protocol Testing**: Testing with other power supply models
3. **Web Interface**: UI/UX improvements
4. **Documentation**: User guides, troubleshooting, etc.

## Related Projects

This project is a fork of [PowerLinkESP](https://github.com/dobrishinov/PowerLinkESP) by dobrishinov, with significant enhancements for dual PSU support and additional features.

