# gpio

Simple actions with pins

```
gpio list
gpio read PIN
gpio write PIN 0|1
gpio mode PIN in|out|pullup|pulldown|od
gpio pwm PIN HZ DUTY
gpio adc PIN
```

PIN: `P3` is a pin of the board, `ext4` of the extension module.

- `list` — pins, what they can do and what uses them
- `read`, `write` — read / set the level
- `mode` — input, output, pull-up or pull-down, open drain
- `pwm` — PWM: DUTY 0..1, HZ 0 turns it off
- `adc` — voltage in millivolts

See also: [ext](ext.md), [i2cdetect](i2cdetect.md).
