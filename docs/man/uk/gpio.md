# gpio

Прості дії з пінами

```
gpio list
gpio read PIN
gpio write PIN 0|1
gpio mode PIN in|out|pullup|pulldown|od
gpio pwm PIN HZ DUTY
gpio adc PIN
```

PIN: `P3` — пін плати, `ext4` — модуля розширення.

- `list` — піни, що вміють і чим зайняті
- `read`, `write` — прочитати / поставити рівень
- `mode` — вхід, вихід, підтяжка вгору чи вниз, відкритий стік
- `pwm` — ШІМ: DUTY 0..1, HZ 0 — вимкнути
- `adc` — напруга в мілівольтах

Див. також: [ext](ext.md), [i2cdetect](i2cdetect.md).
