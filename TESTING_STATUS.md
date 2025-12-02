# Testing Status & Known Limitations

## ⚠️ IMPORTANT WARNINGS

**This is a development branch. Use at your own risk.**

## Tested Hardware

### Fully Tested
- **Model**: Nice-Power NC1-SPPS-D3010-Black
- **Type**: 32V 10A Dual Power Supply
- **Configuration**: Two independent supplies (NOT parallel mode)
- **Serial Interface**: Single UART interface controlling both PSUs
- **Status**: ✅ Core functionality tested and working

### Partially Tested
- **Battery Charging (CC/CV)**: ✅ Briefly tested with basic settings
  - CC/CV transition works
  - Cutoff detection works
  - **Note**: More extensive testing recommended before production use

### Not Tested
- **Parallel Function**: ❌ Not tested - device operates as two independent supplies only
- **Single PSU Models**: ⚠️ Expected to work (based on original PowerLinkESP fork), but not tested
- **Other Power Supply Brands**: ❌ Not tested
  - Protocol templates exist for: Siglent, Rigol, Korad, SCPI
  - These are untested and may require adjustments

## Known Issues

1. **Web Interface**: Requires significant updates and improvements
   - Current state: Functional but needs UI/UX improvements
   - Dashboard works but could be more polished
   - Configuration pages need refinement

2. **Protocol Support**: 
   - Nice-Power dual PSU protocol is fully implemented and tested
   - Other protocol templates exist but are untested
   - Modbus protocol support is planned but not yet implemented

3. **Battery Charging**:
   - Basic functionality tested
   - Advanced features may need more validation
   - Safety limits should be verified for your specific use case

## Recommended Testing Before Production Use

- [ ] Extended battery charging cycles with various battery types
- [ ] Parallel mode testing (if your device supports it)
- [ ] Single PSU model testing (if applicable)
- [ ] Long-term stability testing
- [ ] Network reliability testing
- [ ] OTA update testing
- [ ] Factory reset functionality
- [ ] Triple reset detection

## Contributing Test Results

If you test this firmware with other hardware configurations, please:
1. Open an issue with your test results
2. Include hardware model and configuration details
3. Note any issues or required modifications
4. Share any protocol adjustments needed

