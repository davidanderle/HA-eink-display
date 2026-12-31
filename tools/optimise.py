"""Builds the libraries (LVGL, it8951...) with -O3. src/CMakeLists.txt does the same
for the app. As ESP-IDF doesn't do any heavy lifting, it's optimised for size, see
sdkconfig.defaults."""
Import("env")  # noqa: F821 (provided by PlatformIO)

for lib in env.GetLibBuilders():  # noqa: F821
    lib.env.Append(CCFLAGS=["-O3"])
