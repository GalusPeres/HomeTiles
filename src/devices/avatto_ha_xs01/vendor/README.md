# Third-party code and sources

The CHSC5448 touch driver in `chsc5448.cpp` / `chsc5448.h` follows the
register protocol of Zephyr's `drivers/input/input_chsc5x.c`, distributed
under Apache-2.0; see `LICENSE-APACHE-2.0.txt`. The implementation is adapted
to the HomeTiles device interface (50 Hz polling, retry and debounce for the
intermittent NACKs and torn frames seen on the HA-XS01).

The FL7703-720 panel timing and init command table in `displays_config.h`
come from the community HA-XS01 ESPHome configuration and AVATTO's X01 GPIO
table (see `../README.md`).

The I2C helper in `i2c.cpp` / `i2c.h` is board glue for the shared
SDA7/SCL8 bus and carries no third-party code.
