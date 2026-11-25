"""MIDI 1.0 base component: codec, MidiPort, virtual ports and the YAML API shared by every MIDI port."""

import logging

from esphome import automation
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import (
    CONF_CHANNEL,
    CONF_DATA,
    CONF_ID,
    CONF_ON_MESSAGE,
    CONF_PRESSURE,
    CONF_TRIGGER_ID,
    CONF_TYPE,
    CONF_VALUE,
)
from esphome.types import ConfigType

_LOGGER = logging.getLogger(__name__)

CODEOWNERS = ["@bibach"]
DOMAIN = "midi"
MULTI_CONF = True
# A transport auto-loads this component; that must not create a virtual port.
MULTI_CONF_NO_DEFAULT = True

CONF_ALLOW_THRU_ECHO = "allow_thru_echo"
CONF_CONTROL = "control"
CONF_NOTE = "note"
CONF_NOTE_ON_VELOCITY_ZERO_AS_NOTE_OFF = "note_on_velocity_zero_as_note_off"
CONF_ON_CHANNEL_PRESSURE = "on_channel_pressure"
CONF_ON_CONTROL_CHANGE = "on_control_change"
CONF_ON_NOTE_OFF = "on_note_off"
CONF_ON_NOTE_ON = "on_note_on"
CONF_ON_PITCH_BEND = "on_pitch_bend"
CONF_ON_POLY_PRESSURE = "on_poly_pressure"
CONF_ON_PROGRAM_CHANGE = "on_program_change"
CONF_ON_REALTIME = "on_realtime"
CONF_ON_SYSEX = "on_sysex"
CONF_PROGRAM = "program"
CONF_SYSEX_MAX_LENGTH = "sysex_max_length"
CONF_THRU = "thru"
CONF_VELOCITY = "velocity"

midi_ns = cg.esphome_ns.namespace("midi")
MidiPort = midi_ns.class_("MidiPort")
MidiMessage = midi_ns.struct("MidiMessage")
MidiMessageConstRef = MidiMessage.operator("ref").operator("const")
MidiType = midi_ns.enum("MidiType", is_class=True)
ByteVectorConstRef = cg.std_vector.template(cg.uint8).operator("ref").operator("const")

# ---------------------------------------------------------------- Validators

validate_channel = cv.int_range(min=1, max=16)
validate_data_byte = cv.int_range(min=0, max=127)
validate_pitch_bend = cv.int_range(min=-8192, max=8191)
validate_bytes = cv.ensure_list(cv.hex_uint8_t)

DATA_BYTE_MAX = 0x7F
SYSEX_START = 0xF0
SYSEX_END = 0xF7
REALTIME_BASE = 0xF8

# Real-time types: YAML name -> (MidiType member, status byte)
REALTIME_TYPES = {
    "clock": (MidiType.Clock, REALTIME_BASE),
    "start": (MidiType.Start, 0xFA),
    "continue": (MidiType.Continue, 0xFB),
    "stop": (MidiType.Stop, 0xFC),
    "active_sensing": (MidiType.ActiveSensing, 0xFE),
    "reset": (MidiType.SystemReset, 0xFF),
}
validate_realtime_type = cv.one_of(*REALTIME_TYPES, lower=True)


def _sysex_payload(value: list[int]) -> list[int]:
    """Constant SysEx bytes, with F0/F7 added when missing; only data bytes in between."""
    if value and value[0] == SYSEX_START:
        value = value[1:]
    if value and value[-1] == SYSEX_END:
        value = value[:-1]
    for byte in value:
        if byte > DATA_BYTE_MAX:
            raise cv.Invalid(
                f"SysEx data bytes must be 0x00-0x7F (got 0x{byte:02X}); "
                "only the first F0 and the last F7 may have bit 7 set"
            )
    return [SYSEX_START, *value, SYSEX_END]


validate_sysex_bytes = cv.All(validate_bytes, _sysex_payload)

# ---------------------------------------------------------------- Triggers

MessageTrigger = midi_ns.class_(
    "MessageTrigger", automation.Trigger.template(MidiMessageConstRef)
)
NoteOnTrigger = midi_ns.class_(
    "NoteOnTrigger", automation.Trigger.template(cg.uint8, cg.uint8, cg.uint8)
)
NoteOffTrigger = midi_ns.class_(
    "NoteOffTrigger", automation.Trigger.template(cg.uint8, cg.uint8, cg.uint8)
)
ControlChangeTrigger = midi_ns.class_(
    "ControlChangeTrigger", automation.Trigger.template(cg.uint8, cg.uint8, cg.uint8)
)
ProgramChangeTrigger = midi_ns.class_(
    "ProgramChangeTrigger", automation.Trigger.template(cg.uint8, cg.uint8)
)
PitchBendTrigger = midi_ns.class_(
    "PitchBendTrigger", automation.Trigger.template(cg.uint8, cg.int16)
)
ChannelPressureTrigger = midi_ns.class_(
    "ChannelPressureTrigger", automation.Trigger.template(cg.uint8, cg.uint8)
)
PolyPressureTrigger = midi_ns.class_(
    "PolyPressureTrigger", automation.Trigger.template(cg.uint8, cg.uint8, cg.uint8)
)
SysexTrigger = midi_ns.class_(
    "SysexTrigger", automation.Trigger.template(ByteVectorConstRef)
)
RealtimeTrigger = midi_ns.class_(
    "RealtimeTrigger", automation.Trigger.template(MidiType)
)

_CHANNEL_FILTER = {cv.Optional(CONF_CHANNEL): cv.ensure_list(validate_channel)}
_NOTE_FILTER = {cv.Optional(CONF_NOTE): cv.ensure_list(validate_data_byte)}
_CONTROL_FILTER = {cv.Optional(CONF_CONTROL): cv.ensure_list(validate_data_byte)}

_NOTE_ARGS = [(cg.uint8, "channel"), (cg.uint8, "note"), (cg.uint8, "velocity")]

# key -> (trigger class, lambda args, extra schema, key of the data1 filter or None)
_CHANNEL_TRIGGERS = {
    CONF_ON_NOTE_ON: (NoteOnTrigger, _NOTE_ARGS, _NOTE_FILTER, CONF_NOTE),
    CONF_ON_NOTE_OFF: (NoteOffTrigger, _NOTE_ARGS, _NOTE_FILTER, CONF_NOTE),
    CONF_ON_CONTROL_CHANGE: (
        ControlChangeTrigger,
        [(cg.uint8, "channel"), (cg.uint8, "control"), (cg.uint8, "value")],
        _CONTROL_FILTER,
        CONF_CONTROL,
    ),
    CONF_ON_PROGRAM_CHANGE: (
        ProgramChangeTrigger,
        [(cg.uint8, "channel"), (cg.uint8, "program")],
        {},
        None,
    ),
    CONF_ON_PITCH_BEND: (
        PitchBendTrigger,
        [(cg.uint8, "channel"), (cg.int16, "value")],
        {},
        None,
    ),
    CONF_ON_CHANNEL_PRESSURE: (
        ChannelPressureTrigger,
        [(cg.uint8, "channel"), (cg.uint8, "pressure")],
        {},
        None,
    ),
    CONF_ON_POLY_PRESSURE: (
        PolyPressureTrigger,
        [(cg.uint8, "channel"), (cg.uint8, "note"), (cg.uint8, "pressure")],
        _NOTE_FILTER,
        CONF_NOTE,
    ),
}


def _trigger_schema(trigger_class, extra=None):
    return automation.validate_automation(
        {
            cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(trigger_class),
            **(extra or {}),
        }
    )


def _has_self_thru(config: ConfigType) -> bool:
    midi_id = config.get(CONF_ID)
    if midi_id is None or midi_id.id is None:
        return False
    return any(target_id.id == midi_id.id for target_id in config.get(CONF_THRU, []))


def _warn_on_self_thru(config: ConfigType) -> ConfigType:
    if _has_self_thru(config) and not config.get(CONF_ALLOW_THRU_ECHO, False):
        _LOGGER.warning(
            "MIDI port '%s' lists itself in 'thru', which could cause message loops "
            "(set %s: true to suppress this warning)",
            config[CONF_ID].id,
            CONF_ALLOW_THRU_ECHO,
        )
    return config


def midi_port_schema(*, warn_on_self_thru: bool = True) -> cv.Schema:
    """Return the shared MIDI port schema.

    Set ``warn_on_self_thru=False`` for transports where RX and TX are independent (e.g. DIN/TRS UART)
    and self-thru is a normal soft-thru pattern.
    """
    schema = cv.Schema(
        {
            cv.Optional(CONF_THRU): cv.ensure_list(cv.use_id(MidiPort)),
            cv.Optional(CONF_ALLOW_THRU_ECHO, default=False): cv.boolean,
            cv.Optional(CONF_SYSEX_MAX_LENGTH, default=128): cv.int_range(
                min=4, max=8192
            ),
            cv.Optional(
                CONF_NOTE_ON_VELOCITY_ZERO_AS_NOTE_OFF, default=True
            ): cv.boolean,
            cv.Optional(CONF_ON_MESSAGE): _trigger_schema(MessageTrigger),
            **{
                cv.Optional(key): _trigger_schema(cls, {**_CHANNEL_FILTER, **extra})
                for key, (cls, _, extra, _) in _CHANNEL_TRIGGERS.items()
            },
            cv.Optional(CONF_ON_SYSEX): _trigger_schema(SysexTrigger),
            cv.Optional(CONF_ON_REALTIME): _trigger_schema(
                RealtimeTrigger,
                {cv.Optional(CONF_TYPE): cv.ensure_list(validate_realtime_type)},
            ),
        }
    )
    if warn_on_self_thru:
        schema = schema.add_extra(_warn_on_self_thru)
    return schema


MIDI_PORT_SCHEMA = midi_port_schema()


async def register_midi_port(var: cg.MockObj, config: ConfigType) -> None:
    """Apply the shared MIDI port options, triggers and thru targets to `var`.

    Call from a transport's to_code() after creating the component. `config` must have been validated with a
    schema that extends MIDI_PORT_SCHEMA (or midi_port_schema(...)).
    """
    # Options first: trigger constructors read sysex_max_length.
    cg.add(var.set_sysex_max_length(config[CONF_SYSEX_MAX_LENGTH]))
    cg.add(
        var.set_note_on_velocity_zero_as_note_off(
            config[CONF_NOTE_ON_VELOCITY_ZERO_AS_NOTE_OFF]
        )
    )
    cg.add(var.set_allow_thru_echo(config[CONF_ALLOW_THRU_ECHO]))

    for conf in config.get(CONF_ON_MESSAGE, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [(MidiMessageConstRef, "msg")], conf)

    for key, (_, args, _, data1_key) in _CHANNEL_TRIGGERS.items():
        for conf in config.get(key, []):
            trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
            if channels := conf.get(CONF_CHANNEL):
                mask = 0
                for channel in channels:
                    mask |= 1 << (channel - 1)
                cg.add(trigger.set_channel_mask(mask))
            if data1_key is not None:
                for value in conf.get(data1_key, []):
                    cg.add(trigger.add_data1(value))
            await automation.build_automation(trigger, args, conf)

    for conf in config.get(CONF_ON_SYSEX, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [(ByteVectorConstRef, "data")], conf)

    for conf in config.get(CONF_ON_REALTIME, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        if types := conf.get(CONF_TYPE):
            mask = 0
            for name in types:
                mask |= 1 << (REALTIME_TYPES[name][1] - REALTIME_BASE)
            cg.add(trigger.set_type_mask(mask))
        await automation.build_automation(trigger, [(MidiType, "type")], conf)

    for target_id in config.get(CONF_THRU, []):
        target = await cg.get_variable(target_id)
        cg.add(var.add_thru_target(target))


# ---------------------------------------------------------------- Virtual port (the `midi:` block)

CONF_LOOPBACK = "loopback"
CONF_ON_SEND = "on_send"

VirtualMidiPort = midi_ns.class_("VirtualMidiPort", cg.Component, MidiPort)
SendTrigger = midi_ns.class_(
    "SendTrigger",
    automation.Trigger.template(ByteVectorConstRef, MidiMessageConstRef),
)


def validate_loopback(config: ConfigType) -> ConfigType:
    """Throw a fatal error on loopback with self-thru."""
    if config.get(CONF_LOOPBACK, False) and _has_self_thru(config):
        raise cv.Invalid(
            f"MIDI port '{config[CONF_ID].id}' lists itself in 'thru' and enables 'loopback', "
            "which causes message loops",
            path=[CONF_THRU],
        )
    return config


CONFIG_SCHEMA = (
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(VirtualMidiPort),
            cv.Optional(CONF_LOOPBACK, default=False): cv.boolean,
            cv.Optional(CONF_ON_SEND): _trigger_schema(SendTrigger),
        }
    )
    .extend(midi_port_schema(warn_on_self_thru=False))
    .extend(cv.COMPONENT_SCHEMA)
    .add_extra(validate_loopback)
)


async def to_code(config: ConfigType) -> None:
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_loopback(config[CONF_LOOPBACK]))
    await register_midi_port(var, config)
    for conf in config.get(CONF_ON_SEND, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(
            trigger, [(ByteVectorConstRef, "data"), (MidiMessageConstRef, "msg")], conf
        )


# ---------------------------------------------------------------- Actions

SendNoteOnAction = midi_ns.class_("SendNoteOnAction", automation.Action)
SendNoteOffAction = midi_ns.class_("SendNoteOffAction", automation.Action)
SendControlChangeAction = midi_ns.class_("SendControlChangeAction", automation.Action)
SendProgramChangeAction = midi_ns.class_("SendProgramChangeAction", automation.Action)
SendPitchBendAction = midi_ns.class_("SendPitchBendAction", automation.Action)
SendChannelPressureAction = midi_ns.class_(
    "SendChannelPressureAction", automation.Action
)
SendPolyPressureAction = midi_ns.class_("SendPolyPressureAction", automation.Action)
SendRealtimeAction = midi_ns.class_("SendRealtimeAction", automation.Action)
SendSysexAction = midi_ns.class_("SendSysexAction", automation.Action)
SendRawAction = midi_ns.class_("SendRawAction", automation.Action)
InjectAction = midi_ns.class_("InjectAction", automation.Action)
IsConnectedCondition = midi_ns.class_("IsConnectedCondition", automation.Condition)

_ID = {cv.GenerateID(): cv.use_id(MidiPort)}
_CHANNEL = {cv.Optional(CONF_CHANNEL, default=1): cv.templatable(validate_channel)}


def _value(key, validator, default=None):
    if default is None:
        return {cv.Required(key): cv.templatable(validator)}
    return {cv.Optional(key, default=default): cv.templatable(validator)}


# action name -> (class, schema fields, [(conf key, setter, C++ type)])
_MESSAGE_ACTIONS = {
    "midi.send_note_on": (
        SendNoteOnAction,
        {
            **_value(CONF_NOTE, validate_data_byte),
            **_value(CONF_VELOCITY, validate_data_byte, 127),
        },
        [(CONF_NOTE, "set_note", cg.uint8), (CONF_VELOCITY, "set_velocity", cg.uint8)],
    ),
    "midi.send_note_off": (
        SendNoteOffAction,
        {
            **_value(CONF_NOTE, validate_data_byte),
            **_value(CONF_VELOCITY, validate_data_byte, 0),
        },
        [(CONF_NOTE, "set_note", cg.uint8), (CONF_VELOCITY, "set_velocity", cg.uint8)],
    ),
    "midi.send_control_change": (
        SendControlChangeAction,
        {
            **_value(CONF_CONTROL, validate_data_byte),
            **_value(CONF_VALUE, validate_data_byte),
        },
        [(CONF_CONTROL, "set_control", cg.uint8), (CONF_VALUE, "set_value", cg.uint8)],
    ),
    "midi.send_program_change": (
        SendProgramChangeAction,
        _value(CONF_PROGRAM, validate_data_byte),
        [(CONF_PROGRAM, "set_program", cg.uint8)],
    ),
    "midi.send_pitch_bend": (
        SendPitchBendAction,
        _value(CONF_VALUE, validate_pitch_bend, 0),
        [(CONF_VALUE, "set_value", cg.int16)],
    ),
    "midi.send_channel_pressure": (
        SendChannelPressureAction,
        _value(CONF_PRESSURE, validate_data_byte),
        [(CONF_PRESSURE, "set_pressure", cg.uint8)],
    ),
    "midi.send_poly_pressure": (
        SendPolyPressureAction,
        {
            **_value(CONF_NOTE, validate_data_byte),
            **_value(CONF_PRESSURE, validate_data_byte),
        },
        [(CONF_NOTE, "set_note", cg.uint8), (CONF_PRESSURE, "set_pressure", cg.uint8)],
    ),
}


def _register_message_action(name, action_class, schema, fields):
    @automation.register_action(name, action_class, schema, synchronous=True)
    async def _to_code(config, action_id, template_arg, args):
        parent = await cg.get_variable(config[CONF_ID])
        var = cg.new_Pvariable(action_id, template_arg, parent)
        channel = await cg.templatable(config[CONF_CHANNEL], args, cg.uint8)
        cg.add(var.set_channel(channel))
        for key, setter, type_ in fields:
            value = await cg.templatable(config[key], args, type_)
            cg.add(getattr(var, setter)(value))
        return var


for _name, (_cls, _schema, _fields) in _MESSAGE_ACTIONS.items():
    _register_message_action(
        _name, _cls, cv.Schema({**_ID, **_CHANNEL, **_schema}), _fields
    )


@automation.register_action(
    "midi.send_realtime",
    SendRealtimeAction,
    cv.maybe_simple_value(
        {**_ID, cv.Required(CONF_TYPE): cv.templatable(validate_realtime_type)},
        key=CONF_TYPE,
    ),
    synchronous=True,
)
async def send_realtime_to_code(config, action_id, template_arg, args):
    parent = await cg.get_variable(config[CONF_ID])
    var = cg.new_Pvariable(action_id, template_arg, parent)
    type_ = await cg.templatable(
        config[CONF_TYPE], args, MidiType, to_exp=lambda name: REALTIME_TYPES[name][0]
    )
    cg.add(var.set_type(type_))
    return var


async def _bytes_action_to_code(config, action_id, template_arg, args):
    parent = await cg.get_variable(config[CONF_ID])
    var = cg.new_Pvariable(action_id, template_arg, parent)
    data = config[CONF_DATA]
    if cg.is_template(data):
        fn = await cg.templatable(data, args, cg.std_vector.template(cg.uint8))
        cg.add(var.set_data_template(fn))
    else:
        cg.add(var.set_data_static(data))
    return var


def _bytes_schema(validator):
    return cv.maybe_simple_value(
        {**_ID, cv.Required(CONF_DATA): cv.templatable(validator)}, key=CONF_DATA
    )


automation.register_action(
    "midi.send_sysex",
    SendSysexAction,
    _bytes_schema(validate_sysex_bytes),
    synchronous=True,
)(_bytes_action_to_code)
automation.register_action(
    "midi.send_raw", SendRawAction, _bytes_schema(validate_bytes), synchronous=True
)(_bytes_action_to_code)
automation.register_action(
    "midi.inject", InjectAction, _bytes_schema(validate_bytes), synchronous=True
)(_bytes_action_to_code)


# ---------------------------------------------------------------- Conditions


@automation.register_condition(
    "midi.is_connected",
    IsConnectedCondition,
    automation.maybe_simple_id(_ID),
)
async def is_connected_to_code(config, condition_id, template_arg, args):
    parent = await cg.get_variable(config[CONF_ID])
    return cg.new_Pvariable(condition_id, template_arg, parent)
