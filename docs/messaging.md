# Messaging

Gameplay code is wired together with event buses that use text ids. This file covers the mailbox of a node, the bus of a scene, the events an animation publishes, and the values an event can carry.

Handlers attach with `subscribe`. There is no reflection and no `onEvent` method to override.

## Node mailbox

Each `Node` has its own `EventBus`, reached with `local()`.

```cpp
node->local().subscribe("attack_animation_ended", []{ /* ... */ });
node->local().publish("attack_animation_ended");
```

- The mailbox is cleared in `~Node()`.
- `publish` is synchronous: the handlers run before it returns.
- An event may carry values. See [Arguments](#arguments).

A UI widget has a mailbox of the same kind.

## Scene bus

Each scene has one bus for events that are not tied to a node, reached with `events()`.

```cpp
scene.events().subscribe("lever.yard.pulled", []{ /* ... */ });
scene.events().publish("lever.yard.pulled");
```

The bus belongs to the scene. It dies with the scene, and it is cleared when a successful `load` tears the old content down. It is not a singleton that lives for the whole process.

## Subscriptions

`subscribe` returns an `EventBus::Subscription`, a number that is never 0 for a valid subscription.

| Call | What it does |
| --- | --- |
| `subscribe(id, handler)` | Adds a handler and returns its subscription. |
| `unsubscribe(sub)` | Removes it. It is safe to call it twice, or after the handler is gone. |
| `publish(id)` / `publish(id, args)` | Runs the handlers of that id. |
| `clear()` | Drops every handler. |

### Order and re-entrancy

- Handlers run in the order they subscribed.
- `publish` takes a snapshot of the matching handlers before it calls them. A handler may subscribe, unsubscribe or publish. A handler added during a publish does not run until a later publish.

### Ids

An id is hashed with `std::hash` when it is subscribed or published, and ids are compared by that hash only. Two different texts that collide share a channel. This is rare.

## Animation keys

An event key of an `Animator` publishes its `message` on the mailbox of the animated node: `Animator::publishRange` calls `root->local().publish(event.message, event.args)`.

A key may carry arguments in the clip file:

```json
"events": [{"t": 0.5, "message": "footstep", "args": {"foot": "left", "volume": 0.8, "offset": [0, 0, 1]}}]
```

Each value is `true` or `false`, a number, a text, or three numbers (a `vector3`). Any other value is logged and left out.

## Arguments

An event may carry a few values by name, in an `EventArgs` (`EventBus.h`). It works the same on a node's mailbox, on a widget's and on the scene bus.

```cpp
node->local().publish("hit", mh::EventArgs().set("damage", 12).set("from", attacker).set("at", point));

node->local().subscribe("hit", [this](const mh::EventArgs& args) {
    m_health -= args.getInt("damage");
    mh::Node* from = args.getNode("from");
});
```

### Values

The kinds of value are `bool`, `int`, `float`, `std::string`, `vector3` and `Node*`. Setting a name twice keeps the last value.

### Getters

| Getter | Fallback when the name is missing or holds another kind |
| --- | --- |
| `getBool(name, fallback = false)` | `fallback` |
| `getInt(name, fallback = 0)` | `fallback` |
| `getFloat(name, fallback = 0)` | `fallback` |
| `getString(name, fallback = {})` | `fallback` |
| `getVector3(name, fallback = {})` | `fallback` |
| `getNode(name)` | `nullptr` |

- A number converts: `getFloat` reads an int, and `getInt` truncates a float.
- `getInt` reads a bool as 1 or 0, and `getBool` reads an int as "not zero".
- `has(name)` tells whether the name is there.
- `empty()`, `size()`, `nameAt(index)` and `valueAt(index)` list the values in the order they were set.

### Handlers with and without arguments

The two kinds of handler mix on one id. A handler with no parameter also runs when the event carries values. A handler that takes `EventArgs` gets an empty one from `publish(id)`.

`subscribe(id, {})` does not compile, because `{}` could be either kind of handler. Name the type: `mh::EventBus::Handler{}`.

### Lifetime

The `EventArgs` lives for the publish only. A handler that needs a value later copies it. A `Node*` is not kept alive by the event: the node must outlive the publish.

## Limits

- The editor has no place to author event ids or lists of listeners. Ids are written in code and in clip files.
- Events are not typed in C++: an event is an id and named values, not a struct.
- The `finished` event that a widget publishes when one of its tweens ends carries no arguments.
