# Coordinates of pieces that come from a left-handed engine

How to convert the position, rotation and scale of a piece placed in a scene of a left-handed engine, one that negates X when it imports an FBX, so that it lands in the same place in this engine.

## Who applies the rule

The agent that places transforms applies this rule. The FBX importer does not: it does not convert the model to a left-handed space. A Y-up FBX keeps `(x, y, z)`.

For this engine's own axes and units, see `guide(topic="engine")`.

## The conversion

The other engine negates X when it imports that FBX. To place the same piece in this engine:

| Value | The other engine | This engine |
|---|---|---|
| Position | `(x, y, z)` | `(−x, y, z)` |
| Rotation | quaternion `(x, y, z, w)` | quaternion `(x, −y, −z, w)`, then converted to euler in YXZ order |
| Scale | `(x, y, z)` | `(x, y, z)` |

## Pitfalls

- Do not negate a single component of the euler. Negating Z leaves the pieces on the other side of the room, each one turned 180°.
- A piece with identity rotation does not show the mistake. Compare two pieces that face each other.
- A `.blend` file is Z-up and does not use this rule.
