# Behaviours

This topic covers behaviours through MCP: listing the types, reloading the behaviours DLL, attaching behaviours to nodes and setting their fields, the level script and the session scripts. It also describes how a behaviour drives an `Animator`.

## Types and reload

`list_behaviour_types` lists ids, names and fields.

`reload_behaviours` compiles the solution in `Behaviours/` of the open project and reloads that DLL in the editor. It does not touch the engine files.

## Create a new behaviour class

MCP does not create the C++ class. A new class is added in the editor with Behaviours → New, in the `Behaviours/` folder of the project. Then call `reload_behaviours`.

## Behaviours on a node

| Tool | What it does |
| --- | --- |
| `list_node_behaviours(name)` | Lists the behaviours on a node. |
| `attach_behaviour(name, typeId, fields)` | Attaches a behaviour. A duplicate is rejected. |
| `remove_behaviour(name, typeId)` | Removes a behaviour. |
| `set_behaviour_field(name, typeId, field, value)` | Sets one field. The behaviour must already be on the node. |

Value types: bool, int, float, string, vec3 and enum.

Minimal example with behaviours of the sample project: `attach_behaviour` with `SelfRotate`, then `set_behaviour_field` on the field `degreesPerSecond`. `CameraFollow` is attached to the camera and, in late update, looks at the node named by `targetName`.

## Level script

The level script has no node. The tools are `get_level_script`, `set_level_script(typeId, fields)` and `set_level_script_field(field, value)`.

- An empty `typeId` removes the level script.
- An unknown id is `type_not_found`, and the current script stays.
- Changing the type stores the default fields of that type and then applies `fields` if you passed them.
- The same type without `fields` does not touch the values.
- Call `save_scene` to persist `levelScript` in the file.
- These three tools are rejected while a prefab is being edited.

## Session scripts

The tools are `get_session_scripts` and `set_session_scripts(scripts)`.

- The list replaces the previous one and is saved at once.
- A loaded type that is not a session type is `not_session`, and the file does not change.
- An id that is not loaded yet is kept.
- A duplicate is `script_duplicate`.
- An empty list clears the session scripts.
- The level script is not part of this list.

## Order of the lists in the editor

In the editor, the Prefabs panel, the Behaviours panel, the Game Objects → Components menu, the level script combo and the behaviour sections of the Inspector list the visible name from A to Z. The order stored on the node does not change.

## Drive an `Animator` from a behaviour

### Who does what

- The animation graph is built in the `onStart` of the behaviour. The scene does not store it.
- The `Animator` is already a child of the character: the behaviour finds it and does not create it.
- The scene calls `update`. The behaviour only calls `setState` and `onEvent`.

### Clips in memory

A clip that has been read stays in memory. Changing state does not check the date of the file again.

Reimporting the clip drops that copy. An animator that is already playing it drops it when it changes to another path.

### States and transitions

Each state names a clip. The third argument of `addState` is the loop flag: `false` for a jump. When such a clip reaches its end, the `Animator` emits the event `finished`.

`addTransition(from, event, to, blend)` is an edge of that state. The blend is in seconds; zero cuts.

`addAnyTransition` applies from any state, and an edge of the current state wins over it.

An event without an edge leaves the state as it is.

`setState` is the forced jump, used to appear in a state.

```cpp
mh::Animator* CharacterAnim::findAnimator(mh::Node* root)
{
    if (!root)
    {
        return nullptr;
    }
    for (const auto& child : root->children())
    {
        if (!child)
        {
            continue;
        }
        for (const auto& object : child->objects())
        {
            if (object)
            {
                if (mh::Animator* animator = object->asAnimator())
                {
                    return animator;
                }
            }
        }
    }
    return nullptr;
}

void CharacterAnim::onStart()
{
    m_animator = findAnimator(node());
    if (!m_animator)
    {
        return;
    }
    m_animator->addState("idle", "characters/idle.mhclip", true);
    m_animator->addState("run", "characters/run.mhclip", true);
    m_animator->addState("jump", "characters/jump.mhclip", false);
    m_animator->addState("dead", "characters/dead.mhclip", false);
    m_animator->addTransition("idle", "move", "run", 0.1f);
    m_animator->addTransition("run", "stop", "idle", 0.1f);
    m_animator->addTransition("idle", "jump", "jump", 0.f);
    m_animator->addTransition("run", "jump", "jump", 0.f);
    m_animator->addTransition("jump", "finished", "idle", 0.05f);
    m_animator->addAnyTransition("dead", "dead", 0.f);
    m_animator->setState("idle");
}

void CharacterAnim::onUpdate(float)
{
    if (!m_animator)
    {
        return;
    }
    if (m_dead)
    {
        m_animator->onEvent("dead");
    }
    else if (m_jump)
    {
        m_animator->onEvent("jump");
    }
    else if (m_moving)
    {
        m_animator->onEvent("move");
    }
    else
    {
        m_animator->onEvent("stop");
    }
}
```

In this example:

- `onEvent` returns false if nothing changed.
- `move` in idle enters run.
- `stop` in idle has no edge, and idle continues.
- `finished` is not published by hand: the clip that does not loop emits it.

### `mh::StateMachine`

`mh::StateMachine` is the same table for a use that does not play clips. Its calls are `setRelation`, `setAnyRelation`, `setState` and `onEvent`.

Whoever built the edge interprets its float. The `Animator` stores the blend there. The machine does not open clips.

## More

`docs/game-behaviours.md` is the reference for writing behaviours. See `guide(topic="input")` for input actions.
