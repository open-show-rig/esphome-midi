"""Test-only transport: a MIDI port that logs what it sends. Used to check that `midi` works when it is only
auto-loaded by a transport and the config has no `midi:` block."""

import esphome.codegen as cg
from esphome.components import midi
import esphome.config_validation as cv
from esphome.const import CONF_ID

AUTO_LOAD = ["midi"]
DOMAIN = "midi_test_stub"
MULTI_CONF = True

midi_test_stub_ns = cg.esphome_ns.namespace("midi_test_stub")
MidiTestStubPort = midi_test_stub_ns.class_(
    "MidiTestStubPort", cg.Component, midi.MidiPort
)

CONFIG_SCHEMA = (
    cv.Schema({cv.GenerateID(): cv.declare_id(MidiTestStubPort)})
    .extend(midi.MIDI_PORT_SCHEMA)
    .extend(cv.COMPONENT_SCHEMA)
)

FINAL_VALIDATE_SCHEMA = midi.final_validate_midi_port


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    await midi.register_midi_port(var, config)
