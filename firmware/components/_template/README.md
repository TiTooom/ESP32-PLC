# Component template

Role: drives one output pin from a program. Copy this folder to
`components/<your_type>/` to write a component; the steps are in
[docs/components.md](../../../docs/components.md).

## Wiring

Anything driven by a 3.3 V logic pin, such as an LED with its resistor.

## Pins

| Pin | Type | Direction |
|---|---|---|
| `ON` | BOOL | input |
| `STATE` | BOOL | output: what was written |

## In a board profile

```json
{ "type": "template", "name": "lamp", "output": 21, "inverted": false }
```

At rest (stop, fault, silent program) the pin is off, high if `inverted`.
