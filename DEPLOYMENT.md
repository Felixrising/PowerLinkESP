# Deployment Guide

## Creating the Development Branch

Follow these steps to create and push the development branch to GitHub:

### 1. Check Current Status
```bash
git status
git branch
```

### 2. Create Development Branch
```bash
# Create and switch to new dev branch
git checkout -b dev


### 3. Stage All Changes
```bash
# Add all modified and new files
git add .

# Or selectively add files:
git add README.md TESTING_STATUS.md FUTURE_PLANS.md src/ platformio.ini partitions_xiao.csv
```

### 4. Commit Changes
```bash
git commit -m "Dev branch: PowerLinkESP Duo Plus - Dual PSU support with battery charging

- Enhanced dual PSU control for Nice-Power NC1-SPPS-D3010-Black
- Battery charging with CC/CV support (briefly tested)
- Improved boot timing and WiFi setup
- Triple reset detection for factory reset
- WiFi credentials detection with RSSI reporting
- Intermediate button states for better UX
- Fixed PSU2 ON/OFF commands (27/28)
- Web interface functional but needs improvements
- Modbus support planned (not yet implemented)

⚠️ WARNING: Only dual PSU model tested, parallel mode not tested
⚠️ Web interface requires significant improvements
⚠️ Other power supply protocols untested"
```

### 5. Push to GitHub
```bash
# Set upstream and push (first time)
git push -u origin dev

# Or if branch already exists remotely:
git push origin dev
```

### 6. Create Pull Request (Optional)
After pushing, you can create a pull request on GitHub:
1. Go to your repository: https://github.com/Felixrising/PowerLinkESP-DuoPlus
2. Click "Compare & pull request"
3. Set base branch to `main` (or `master`) and compare branch to `dev`
4. Add description referencing the testing status and limitations

## Repository Information

- **Repository**: https://github.com/Felixrising/PowerLinkESP-DuoPlus.git
- **Project Name**: PowerLinkESP-DuoPlus
- **Forked From**: https://github.com/dobrishinov/PowerLinkESP
- **License**: GPL-3.0

## Branch Strategy

- **`main`/`master`**: Stable releases (when ready)
- **`dev`/`development`**: Active development branch
- **Feature branches**: For specific features (e.g., `feature/modbus`, `feature/web-ui`)

## Before Pushing

Make sure you've:
- ✅ Updated README.md with project name and warnings
- ✅ Created TESTING_STATUS.md with testing details
- ✅ Created FUTURE_PLANS.md with planned features
- ✅ Reviewed .gitignore to exclude build artifacts
- ✅ Tested that code compiles
- ✅ Documented known limitations

