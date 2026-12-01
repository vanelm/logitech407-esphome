"""
Shared Logitech Z407 BLE protocol constants (header-only).

Pulled in via AUTO_LOAD from z407_controller / z407_dial. When using
external_components with an explicit `components:` list, include
`z407_protocol` alongside them.
"""
import esphome.config_validation as cv

CODEOWNERS = ["@vanelm"]

# No user-facing YAML key — AUTO_LOAD registers this package for the header path
CONFIG_SCHEMA = cv.Schema({})


async def to_code(config):
    pass
