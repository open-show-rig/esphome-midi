"""MIDI 1.0 base component: codec, MidiPort, virtual ports and the YAML API shared by every MIDI port."""

from collections.abc import Callable
import logging

from esphome import automation
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.const import (
    CONF_CHANNEL,
    CONF_DATA,
    CONF_DIRECTION,
    CONF_ID,
    CONF_ON_CONNECT,
    CONF_ON_DISCONNECT,
    CONF_ON_MESSAGE,
    CONF_PRESSURE,
    CONF_TRIGGER_ID,
    CONF_TYPE,
    CONF_VALUE,
)
from esphome.core import CORE, EsphomeError, Lambda
import esphome.final_validate as fv
from esphome.types import ConfigType

_LOGGER = logging.getLogger(__name__)

CODEOWNERS = ["@bibach"]
DOMAIN = "midi"
MULTI_CONF = True
# A transport auto-loads this component; that must not create a virtual port.
MULTI_CONF_NO_DEFAULT = True

CONF_ALLOW_THRU_ECHO = "allow_thru_echo"
CONF_CONTROL = "control"
CONF_DATA1 = "data1"
CONF_DATA2 = "data2"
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
CONF_PRESERVE_ORIGIN = "preserve_origin"
CONF_PROGRAM = "program"
CONF_SYSEX_MAX_LENGTH = "sysex_max_length"
CONF_THRU = "thru"
CONF_VELOCITY = "velocity"

midi_ns = cg.esphome_ns.namespace("midi")
MidiPort = midi_ns.class_("MidiPort")
MidiMessage = midi_ns.struct("MidiMessage")
MidiMessageConstRef = MidiMessage.operator("ref").operator("const")
MidiType = midi_ns.enum("MidiType", is_class=True)
ByteSpan = cg.std_span.template(cg.uint8.operator("const"))

# ---------------------------------------------------------------- Validators

validate_channel = cv.int_range(min=1, max=16)
validate_data_byte = cv.int_range(min=0, max=127)
validate_pitch_bend = cv.int_range(min=-8192, max=8191)
validate_bytes = cv.ensure_list(cv.hex_uint8_t)

DIRECTION_INPUT = "input"
DIRECTION_OUTPUT = "output"
DIRECTION_BOTH = "both"
DIRECTION_FLAGS: dict[str, tuple[bool, bool]] = {
    DIRECTION_INPUT: (True, False),
    DIRECTION_OUTPUT: (False, True),
    DIRECTION_BOTH: (True, True),
}
validate_direction = cv.one_of(
    DIRECTION_INPUT, DIRECTION_OUTPUT, DIRECTION_BOTH, lower=True
)

_DIRECTION_RESOLVERS: dict[
    str, Callable[[ConfigType, ConfigType], tuple[bool, bool]]
] = {}


def register_direction_resolver(
    domain: str, resolver: Callable[[ConfigType, ConfigType], tuple[bool, bool]]
) -> None:
    """Register a default (rx, tx) resolver for a transport whose direction can be auto-detected."""
    _DIRECTION_RESOLVERS[domain] = resolver


def resolve_port_direction(port_id, full_config=None) -> tuple[bool, bool]:
    """Return effective (rx, tx) for `port_id` from `full_config` (or the active ESPHome config)."""
    fconf = full_config
    if fconf is None:
        fconf = fv.full_config.get(None) or CORE.config
    if fconf is None:
        return True, True
    try:
        path = fconf.get_path_for_id(port_id)
        port_conf = fconf.get_config_for_path(path[:-1])
    except (AttributeError, KeyError, IndexError):
        return True, True
    if CONF_DIRECTION in port_conf:
        return DIRECTION_FLAGS[port_conf[CONF_DIRECTION]]
    domain = path[0] if path else None
    if domain in _DIRECTION_RESOLVERS:
        return _DIRECTION_RESOLVERS[domain](port_conf, fconf)
    return True, True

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

# Non-SysEx message types accepted by `midi.send`
MIDI_MESSAGE_TYPES = {
    "note_off": MidiType.NoteOff,
    "note_on": MidiType.NoteOn,
    "poly_pressure": MidiType.PolyPressure,
    "control_change": MidiType.ControlChange,
    "program_change": MidiType.ProgramChange,
    "channel_pressure": MidiType.ChannelPressure,
    "pitch_bend": MidiType.PitchBend,
    "time_code_quarter_frame": MidiType.TimeCodeQuarterFrame,
    "song_position": MidiType.SongPosition,
    "song_select": MidiType.SongSelect,
    "tune_request": MidiType.TuneRequest,
    **{name: enum_val for name, (enum_val, _) in REALTIME_TYPES.items()},
}
validate_midi_type = cv.one_of(*MIDI_MESSAGE_TYPES, lower=True)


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

ConnectTrigger = midi_ns.class_("ConnectTrigger", automation.Trigger.template())
DisconnectTrigger = midi_ns.class_("DisconnectTrigger", automation.Trigger.template())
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
    "SysexTrigger", automation.Trigger.template(ByteSpan)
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


def _sync_trigger_schema(trigger_class, context: str, data_desc: str, extra=None):
    return automation.validate_synchronous_automation(
        context,
        data_desc,
        extra_schema={
            cv.GenerateID(CONF_TRIGGER_ID): cv.declare_id(trigger_class),
            **(extra or {}),
        },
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
            cv.Optional(CONF_DIRECTION): validate_direction,
            cv.Optional(CONF_THRU): cv.ensure_list(cv.use_id(MidiPort)),
            cv.Optional(CONF_ALLOW_THRU_ECHO, default=False): cv.boolean,
            cv.Optional(CONF_SYSEX_MAX_LENGTH, default=128): cv.int_range(
                min=4, max=8192
            ),
            cv.Optional(
                CONF_NOTE_ON_VELOCITY_ZERO_AS_NOTE_OFF, default=True
            ): cv.boolean,
            cv.Optional(CONF_ON_CONNECT): _trigger_schema(ConnectTrigger),
            cv.Optional(CONF_ON_DISCONNECT): _trigger_schema(DisconnectTrigger),
            cv.Optional(CONF_ON_MESSAGE): _sync_trigger_schema(
                MessageTrigger, "midi on_message", "msg"
            ),
            **{
                cv.Optional(key): _trigger_schema(cls, {**_CHANNEL_FILTER, **extra})
                for key, (cls, _, extra, _) in _CHANNEL_TRIGGERS.items()
            },
            cv.Optional(CONF_ON_SYSEX): _sync_trigger_schema(
                SysexTrigger, "midi on_sysex", "data"
            ),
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
    cg.add(var.set_port_id(config[CONF_ID].id))
    rx_enabled, tx_enabled = resolve_port_direction(config[CONF_ID], CORE.config)
    if not rx_enabled:
        cg.add(var.set_rx_enabled(False))
    if not tx_enabled:
        cg.add(var.set_tx_enabled(False))
    cg.add(var.set_sysex_max_length(config[CONF_SYSEX_MAX_LENGTH]))
    cg.add(
        var.set_note_on_velocity_zero_as_note_off(
            config[CONF_NOTE_ON_VELOCITY_ZERO_AS_NOTE_OFF]
        )
    )
    cg.add(var.set_allow_thru_echo(config[CONF_ALLOW_THRU_ECHO]))

    for conf in config.get(CONF_ON_CONNECT, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

    for conf in config.get(CONF_ON_DISCONNECT, []):
        trigger = cg.new_Pvariable(conf[CONF_TRIGGER_ID], var)
        await automation.build_automation(trigger, [], conf)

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
        await automation.build_automation(trigger, [(ByteSpan, "data")], conf)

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
    automation.Trigger.template(ByteSpan, MidiMessageConstRef),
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
            cv.Optional(CONF_ON_SEND): _sync_trigger_schema(
                SendTrigger, "midi on_send", "data/msg"
            ),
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
            trigger, [(ByteSpan, "data"), (MidiMessageConstRef, "msg")], conf
        )


# ---------------------------------------------------------------- Actions

SendMessageAction = midi_ns.class_("SendMessageAction", automation.Action)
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
_CHANNEL = {cv.Optional(CONF_CHANNEL): cv.templatable(validate_channel)}
_PRESERVE_ORIGIN = {cv.Optional(CONF_PRESERVE_ORIGIN): cv.boolean}


def _optional_value(key, validator):
    return {cv.Optional(key): cv.templatable(validator)}


_INTEGER_ARG_TYPES = frozenset({str(cg.uint8), str(cg.int16), str(cg.int32)})


def _has_arg(args, name: str, expected_type) -> bool:
    expected = str(expected_type)
    for arg_type, arg_name in args:
        if arg_name != name:
            continue
        actual = str(arg_type)
        if actual == expected or (
            expected == str(cg.int32) and actual in _INTEGER_ARG_TYPES
        ):
            return True
    return False


def _has_msg_arg(args) -> bool:
    return _has_arg(args, "msg", MidiMessageConstRef)


async def _resolve_field(
    config: ConfigType,
    key: str,
    args,
    cpp_type,
    *,
    action_name: str,
    msg_expr: str | None = None,
    fallback=None,
    to_exp=None,
):
    """Resolve a send-action field.

    Returns (expression, from_context), where `from_context` is True iff the value was inherited from the
    enclosing MIDI trigger without an explicit override or static fallback.
    """
    if key in config:
        return await cg.templatable(config[key], args, cpp_type, to_exp=to_exp), False
    if _has_arg(args, key, cpp_type):
        return await cg.templatable(Lambda(f"return {key};"), args, cpp_type), True
    if msg_expr is not None and _has_msg_arg(args):
        return await cg.templatable(Lambda(f"return {msg_expr};"), args, cpp_type), True
    if fallback is not None:
        return await cg.templatable(fallback, args, cpp_type, to_exp=to_exp), False
    raise EsphomeError(
        f"'{action_name}' requires '{key}' when not invoked inside a matching MIDI trigger"
    )


def _check_send_target_tx(action_name: str, target_id) -> None:
    _, tx = resolve_port_direction(target_id, CORE.config)
    if not tx:
        raise EsphomeError(
            f"Action '{action_name}' targets MIDI port '{target_id}', which has no TX (input-only)"
        )


def _apply_preserve_origin(var, config: ConfigType, auto_preserve: bool) -> None:
    preserve = config.get(CONF_PRESERVE_ORIGIN, auto_preserve)
    if preserve:
        cg.add(var.set_preserve_origin(True))


@automation.register_action(
    "midi.send",
    SendMessageAction,
    automation.maybe_simple_id(
        cv.Schema(
            {
                **_ID,
                cv.Optional(CONF_TYPE): cv.templatable(validate_midi_type),
                **_CHANNEL,
                **_optional_value(CONF_DATA1, validate_data_byte),
                **_optional_value(CONF_DATA2, validate_data_byte),
                **_PRESERVE_ORIGIN,
            }
        )
    ),
    synchronous=True,
)
async def send_message_to_code(config, action_id, template_arg, args):
    _check_send_target_tx("midi.send", config[CONF_ID])
    parent = await cg.get_variable(config[CONF_ID])
    var = cg.new_Pvariable(action_id, template_arg, parent)
    has_msg = _has_msg_arg(args)
    if has_msg:
        base_msg = await cg.templatable(Lambda("return msg;"), args, MidiMessage)
        cg.add(var.set_base_message(base_msg))
    elif CONF_TYPE not in config:
        raise EsphomeError(
            "'midi.send' requires 'type' when not invoked inside on_message or on_send"
        )

    overridden = False
    if CONF_TYPE in config:
        overridden = True
        type_ = await cg.templatable(
            config[CONF_TYPE], args, MidiType, to_exp=lambda name: MIDI_MESSAGE_TYPES[name]
        )
        cg.add(var.set_type(type_))
    if CONF_CHANNEL in config:
        overridden = True
        channel = await cg.templatable(config[CONF_CHANNEL], args, cg.int32)
        cg.add(var.set_channel(channel))
    elif not has_msg and _has_arg(args, CONF_CHANNEL, cg.int32):
        channel = await cg.templatable(Lambda("return channel;"), args, cg.int32)
        cg.add(var.set_channel(channel))
    if CONF_DATA1 in config:
        overridden = True
        data1 = await cg.templatable(config[CONF_DATA1], args, cg.int32)
        cg.add(var.set_data1(data1))
    if CONF_DATA2 in config:
        overridden = True
        data2 = await cg.templatable(config[CONF_DATA2], args, cg.int32)
        cg.add(var.set_data2(data2))

    _apply_preserve_origin(var, config, has_msg and not overridden)
    return var


# action name -> (class, schema fields, [(conf key, setter, C++ type, msg accessor, static fallback)])
# Numeric MIDI parameters use int32 so dynamic lambdas returning negative or oversized values are
# caught and dropped with a warning rather than narrowed/wrapped before range checks.
_MESSAGE_ACTIONS = {
    "midi.send_note_on": (
        SendNoteOnAction,
        {
            **_optional_value(CONF_NOTE, validate_data_byte),
            **_optional_value(CONF_VELOCITY, validate_data_byte),
        },
        [
            (CONF_NOTE, "set_note", cg.int32, "msg.note()", None),
            (CONF_VELOCITY, "set_velocity", cg.int32, "msg.velocity()", 127),
        ],
    ),
    "midi.send_note_off": (
        SendNoteOffAction,
        {
            **_optional_value(CONF_NOTE, validate_data_byte),
            **_optional_value(CONF_VELOCITY, validate_data_byte),
        },
        [
            (CONF_NOTE, "set_note", cg.int32, "msg.note()", None),
            (CONF_VELOCITY, "set_velocity", cg.int32, "msg.velocity()", 0),
        ],
    ),
    "midi.send_control_change": (
        SendControlChangeAction,
        {
            **_optional_value(CONF_CONTROL, validate_data_byte),
            **_optional_value(CONF_VALUE, validate_data_byte),
        },
        [
            (CONF_CONTROL, "set_control", cg.int32, "msg.control()", None),
            (CONF_VALUE, "set_value", cg.int32, "msg.value()", None),
        ],
    ),
    "midi.send_program_change": (
        SendProgramChangeAction,
        _optional_value(CONF_PROGRAM, validate_data_byte),
        [(CONF_PROGRAM, "set_program", cg.int32, "msg.program()", None)],
    ),
    "midi.send_pitch_bend": (
        SendPitchBendAction,
        _optional_value(CONF_VALUE, validate_pitch_bend),
        [(CONF_VALUE, "set_value", cg.int32, "msg.pitch_bend()", 0)],
    ),
    "midi.send_channel_pressure": (
        SendChannelPressureAction,
        _optional_value(CONF_PRESSURE, validate_data_byte),
        [(CONF_PRESSURE, "set_pressure", cg.int32, "msg.pressure()", None)],
    ),
    "midi.send_poly_pressure": (
        SendPolyPressureAction,
        {
            **_optional_value(CONF_NOTE, validate_data_byte),
            **_optional_value(CONF_PRESSURE, validate_data_byte),
        },
        [
            (CONF_NOTE, "set_note", cg.int32, "msg.note()", None),
            (CONF_PRESSURE, "set_pressure", cg.int32, "msg.pressure()", None),
        ],
    ),
}


def _register_message_action(name, action_class, schema, fields):
    @automation.register_action(name, action_class, schema, synchronous=True)
    async def _to_code(config, action_id, template_arg, args):
        _check_send_target_tx(name, config[CONF_ID])
        parent = await cg.get_variable(config[CONF_ID])
        var = cg.new_Pvariable(action_id, template_arg, parent)
        channel, ch_from_ctx = await _resolve_field(
            config,
            CONF_CHANNEL,
            args,
            cg.int32,
            action_name=name,
            msg_expr="msg.channel()",
            fallback=1,
        )
        cg.add(var.set_channel(channel))
        all_from_ctx = ch_from_ctx
        for key, setter, type_, msg_expr, fallback in fields:
            value, from_ctx = await _resolve_field(
                config,
                key,
                args,
                type_,
                action_name=name,
                msg_expr=msg_expr,
                fallback=fallback,
            )
            cg.add(getattr(var, setter)(value))
            all_from_ctx = all_from_ctx and from_ctx
        _apply_preserve_origin(var, config, all_from_ctx)
        return var


for _name, (_cls, _schema, _fields) in _MESSAGE_ACTIONS.items():
    _register_message_action(
        _name,
        _cls,
        automation.maybe_simple_id(
            cv.Schema({**_ID, **_CHANNEL, **_PRESERVE_ORIGIN, **_schema})
        ),
        _fields,
    )


def _maybe_simple_value(schema: dict, *, key: str):
    """Like cv.maybe_simple_value, but treats any dict as the full schema so `key` may be omitted."""
    full_schema = cv.Schema(schema)

    def validator(value):
        if isinstance(value, dict):
            return full_schema(value)
        return full_schema({key: value})

    return validator


@automation.register_action(
    "midi.send_realtime",
    SendRealtimeAction,
    _maybe_simple_value(
        {
            **_ID,
            cv.Optional(CONF_TYPE): cv.templatable(validate_realtime_type),
            **_PRESERVE_ORIGIN,
        },
        key=CONF_TYPE,
    ),
    synchronous=True,
)
async def send_realtime_to_code(config, action_id, template_arg, args):
    _check_send_target_tx("midi.send_realtime", config[CONF_ID])
    parent = await cg.get_variable(config[CONF_ID])
    var = cg.new_Pvariable(action_id, template_arg, parent)
    type_, from_ctx = await _resolve_field(
        config,
        CONF_TYPE,
        args,
        MidiType,
        action_name="midi.send_realtime",
        msg_expr="msg.type()",
        to_exp=lambda name: REALTIME_TYPES[name][0],
    )
    cg.add(var.set_type(type_))
    _apply_preserve_origin(var, config, from_ctx)
    return var


def _register_bytes_send_action(name, action_class, validator, *, allow_msg_sysex=False):
    @automation.register_action(
        name,
        action_class,
        _maybe_simple_value(
            {
                **_ID,
                cv.Optional(CONF_DATA): cv.templatable(validator),
                **_PRESERVE_ORIGIN,
            },
            key=CONF_DATA,
        ),
        synchronous=True,
    )
    async def _to_code(config, action_id, template_arg, args):
        _check_send_target_tx(name, config[CONF_ID])
        parent = await cg.get_variable(config[CONF_ID])
        var = cg.new_Pvariable(action_id, template_arg, parent)
        from_ctx = False
        if CONF_DATA in config:
            data = config[CONF_DATA]
            if cg.is_template(data):
                fn = await cg.templatable(data, args, cg.std_vector.template(cg.uint8))
                cg.add(var.set_data_template(fn))
            else:
                cg.add(var.set_data_static(data))
        elif _has_arg(args, CONF_DATA, ByteSpan):
            fn = await cg.templatable(Lambda("return data;"), args, ByteSpan)
            cg.add(var.set_data_span_template(fn))
            from_ctx = True
        elif allow_msg_sysex and _has_msg_arg(args):
            fn = await cg.templatable(
                Lambda(
                    "return msg.is_sysex() ? "
                    "esphome::midi::ByteSpan(msg.sysex_data, msg.sysex_length) : "
                    "esphome::midi::ByteSpan{};"
                ),
                args,
                ByteSpan,
            )
            cg.add(var.set_data_span_template(fn))
            from_ctx = True
        else:
            raise EsphomeError(
                f"'{name}' requires 'data' when not invoked inside a matching MIDI trigger"
            )
        _apply_preserve_origin(var, config, from_ctx)
        return var


_register_bytes_send_action(
    "midi.send_sysex", SendSysexAction, validate_sysex_bytes, allow_msg_sysex=True
)
_register_bytes_send_action("midi.send_raw", SendRawAction, validate_bytes)


@automation.register_action(
    "midi.inject",
    InjectAction,
    cv.maybe_simple_value(
        {**_ID, cv.Required(CONF_DATA): cv.templatable(validate_bytes)}, key=CONF_DATA
    ),
    synchronous=True,
)
async def inject_to_code(config, action_id, template_arg, args):
    parent = await cg.get_variable(config[CONF_ID])
    var = cg.new_Pvariable(action_id, template_arg, parent)
    data = config[CONF_DATA]
    if cg.is_template(data):
        fn = await cg.templatable(data, args, cg.std_vector.template(cg.uint8))
        cg.add(var.set_data_template(fn))
    else:
        cg.add(var.set_data_static(data))
    return var


# ---------------------------------------------------------------- Final validation

_RECEIVE_TRIGGER_KEYS = (
    CONF_ON_MESSAGE,
    *_CHANNEL_TRIGGERS.keys(),
    CONF_ON_SYSEX,
    CONF_ON_REALTIME,
)

_SEND_ACTION_NAMES = frozenset(
    {
        "midi.send",
        *_MESSAGE_ACTIONS.keys(),
        "midi.send_realtime",
        "midi.send_sysex",
        "midi.send_raw",
    }
)

_KEY_ACTIONS_VALIDATED = "midi_actions_direction_validated"


def _validate_actions_in_tree(node, fconf, path=None) -> None:
    if path is None:
        path = []
    if isinstance(node, list):
        for i, item in enumerate(node):
            _validate_actions_in_tree(item, fconf, [*path, i])
        return
    if not isinstance(node, dict):
        return
    for key, value in node.items():
        if key in _SEND_ACTION_NAMES and isinstance(value, dict) and CONF_ID in value:
            target_id = value[CONF_ID]
            _, tx = resolve_port_direction(target_id, fconf)
            if not tx:
                raise cv.Invalid(
                    f"Action '{key}' targets MIDI port '{target_id}', which has no TX (input-only)",
                    path=[cv.ROOT_CONFIG_PATH, *path, key],
                )
        elif key == "midi.inject" and isinstance(value, dict) and CONF_ID in value:
            target_id = value[CONF_ID]
            rx, _ = resolve_port_direction(target_id, fconf)
            if not rx:
                _LOGGER.warning(
                    "Action 'midi.inject' targets MIDI port '%s', which has no RX (output-only); "
                    "injected bytes will be dropped",
                    target_id,
                )
        _validate_actions_in_tree(value, fconf, [*path, key])


def final_validate_midi_port(config: ConfigType) -> ConfigType:
    """Final-validate direction rules for any MIDI port (thru sources/targets, triggers, and send actions)."""
    fconf = fv.full_config.get()
    port_id = config[CONF_ID]
    rx, _ = resolve_port_direction(port_id, fconf)

    if not rx:
        if config.get(CONF_THRU):
            raise cv.Invalid(
                f"MIDI port '{port_id}' cannot use 'thru' because it has no RX (output-only)",
                path=[CONF_THRU],
            )
        for key in _RECEIVE_TRIGGER_KEYS:
            if config.get(key):
                _LOGGER.warning(
                    "MIDI port '%s' configures '%s' trigger(s), which will never fire because "
                    "this port has no RX (output-only)",
                    port_id,
                    key,
                )

    for target_id in config.get(CONF_THRU, []):
        _, target_tx = resolve_port_direction(target_id, fconf)
        if not target_tx:
            raise cv.Invalid(
                f"MIDI port '{port_id}' cannot list '{target_id}' in 'thru' because "
                f"'{target_id}' has no TX (input-only)",
                path=[CONF_THRU],
            )

    if not fconf.data.get(_KEY_ACTIONS_VALIDATED):
        fconf.data[_KEY_ACTIONS_VALIDATED] = True
        _validate_actions_in_tree(fconf, fconf)

    return config


def _final_validate_virtual_port(config: ConfigType) -> ConfigType:
    final_validate_midi_port(config)
    fconf = fv.full_config.get()
    port_id = config[CONF_ID]
    rx, tx = resolve_port_direction(port_id, fconf)
    if config.get(CONF_LOOPBACK, False) and (not rx or not tx):
        raise cv.Invalid(
            f"Virtual MIDI port '{port_id}' with 'loopback: true' requires 'direction: both'",
            path=[CONF_LOOPBACK],
        )
    if not tx and config.get(CONF_ON_SEND):
        _LOGGER.warning(
            "MIDI port '%s' configures 'on_send' trigger(s), which will never fire because "
            "this port has no TX (input-only)",
            port_id,
        )
    return config


FINAL_VALIDATE_SCHEMA = _final_validate_virtual_port


# ---------------------------------------------------------------- Conditions


@automation.register_condition(
    "midi.is_connected",
    IsConnectedCondition,
    automation.maybe_simple_id(_ID),
)
async def is_connected_to_code(config, condition_id, template_arg, args):
    parent = await cg.get_variable(config[CONF_ID])
    return cg.new_Pvariable(condition_id, template_arg, parent)
