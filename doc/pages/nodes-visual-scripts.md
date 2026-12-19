# Visual script nodes {#page-nodes-visual-scripts}

[TOC]

**Level:** Confirmed. **Read first:** [Visual scripts](visual-scripts.md).

Every node of the palette, by palette group. This page is generated from the node catalogue (`getNodeTypes()` of `script/visual/VisualScript.h`): do not edit it by hand. When a node changes, `owl_script_tests_unit_test` fails and writes the new pages to `node-reference/` in its working directory: copy them over `doc/pages/`.

The nodes that call the engine, one per function of the [Lua API](lua-api.md), are left out: their pins are the parameters and the results of the function.

## Events

| Node                                              | Inputs | Outputs                                                             | Description                                                                                                  |
|---------------------------------------------------|--------|---------------------------------------------------------------------|--------------------------------------------------------------------------------------------------------------|
| **On Create** (`event.on_create`)                 | —      | Then (exec)                                                         | Runs once when the scene enters Play.                                                                        |
| **On Update** (`event.on_update`)                 | —      | Then (exec); dt (number)                                            | Runs every frame, with the frame time.                                                                       |
| **On Tick** (`event.on_tick`)                     | —      | Then (exec); dt (number)                                            | Runs every fixed simulation tick, with the tick time.                                                        |
| **On Destroy** (`event.on_destroy`)               | —      | Then (exec)                                                         | Runs when the entity is destroyed or Play ends.                                                              |
| **On Collision** (`event.on_collision`)           | —      | Then (exec); other_id (entity)                                      | Runs when the body starts touching another body.                                                             |
| **On Collision Exit** (`event.on_collision_exit`) | —      | Then (exec); other_id (entity)                                      | Runs when the body stops touching another body.                                                              |
| **On Joint Break** (`event.on_joint_break`)       | —      | Then (exec); other_id (entity)                                      | Runs when a breakable joint of the entity, or linked to it, breaks; with the other entity (0 for the world). |
| **On Trigger Enter** (`event.on_trigger_enter`)   | —      | Then (exec); other_id (entity)                                      | Runs when an entity enters the trigger or the sensor body.                                                   |
| **On Trigger Exit** (`event.on_trigger_exit`)     | —      | Then (exec); other_id (entity)                                      | Runs when an entity leaves the trigger or the sensor body.                                                   |
| **On Triggered** (`event.on_triggered`)           | —      | Then (exec); other_id (entity)                                      | Runs when the trigger fires.                                                                                 |
| **On Interact** (`event.on_interact`)             | —      | Then (exec)                                                         | Runs when the player interacts with the trigger.                                                             |
| **On Timer** (`event.on_timer`)                   | —      | Then (exec)                                                         | Runs when the timer of the trigger elapses.                                                                  |
| **On Block Broken** (`event.on_block_broken`)     | —      | Then (exec); x (integer); y (integer); z (integer); block (integer) | Runs when a voxel player breaks a block, with its position and the id it held.                               |
| **On Block Placed** (`event.on_block_placed`)     | —      | Then (exec); x (integer); y (integer); z (integer); block (integer) | Runs when a voxel player places a block, with its position and its id.                                       |
| **On Player Join** (`event.on_player_join`)       | —      | Then (exec); player (integer)                                       | Runs when a player joins the network session.                                                                |
| **On Player Leave** (`event.on_player_leave`)     | —      | Then (exec); player (integer)                                       | Runs when a player leaves the network session.                                                               |
| **On Lobby Changed** (`event.on_lobby_changed`)   | —      | Then (exec)                                                         | Runs when the lobby changes: a player joined, left, was renamed or became ready.                             |
| **On Match Start** (`event.on_match_start`)       | —      | Then (exec)                                                         | Runs when the networked match starts in the scene.                                                           |
| **On Desync** (`event.on_desync`)                 | —      | Then (exec); tick (integer)                                         | Runs when the world hashes of a lockstep match differ, with the tick.                                        |
| **On Disconnected** (`event.on_disconnected`)     | —      | Then (exec); reason (text)                                          | Runs when this machine leaves the session it joined, with the reason.                                        |
| **Custom Event** (`event.custom`)                 | —      | Then (exec); Arg (any)                                              | Lua function of a chosen name, for a trigger or HUD callback.                                                |

## Flow

| Node                                     | Inputs                                                                  | Outputs                                                    | Description                                                                         |
|------------------------------------------|-------------------------------------------------------------------------|------------------------------------------------------------|-------------------------------------------------------------------------------------|
| **Reroute** (`flow.reroute`)             | In (any)                                                                | Out (any)                                                  | Passes a value on: one wire in, as many out as needed, to tidy the wires.           |
| **Branch** (`flow.branch`)               | Exec (exec); Condition (boolean) = false                                | True (exec); False (exec)                                  | Runs True or False depending on the condition.                                      |
| **Sequence** (`flow.sequence`)           | Exec (exec)                                                             | Then 1 (exec); Then 2 (exec); Then 3 (exec)                | Runs each output in order.                                                          |
| **For Loop** (`flow.for`)                | Exec (exec); First (integer) = 1; Last (integer) = 1; Step (number) = 1 | Body (exec); Index (integer); Completed (exec)             | Runs Body for each integer from First to Last by Step, then Completed.              |
| **While Loop** (`flow.while`)            | Exec (exec); Condition (boolean) = false                                | Body (exec); Completed (exec)                              | Runs Body again while the condition holds, checked before each run, then Completed. |
| **For Each Pair** (`flow.for_each_pair`) | Exec (exec); Table (table)                                              | Body (exec); Key (any); Value (any); Completed (exec)      | Runs Body for each key and value of a table, in no set order, then Completed.       |
| **Break** (`flow.break`)                 | Exec (exec)                                                             | —                                                          | Leaves the loop it runs in: the loop goes on by Completed.                          |
| **Continue** (`flow.continue`)           | Exec (exec)                                                             | —                                                          | Ends this run of the loop body: the loop goes on with its next run.                 |
| **For Each** (`flow.for_each`)           | Exec (exec); List (table)                                               | Body (exec); Index (integer); Item (any); Completed (exec) | Runs Body for each item of a list, in order, then Completed.                        |

## Functions

| Node                                 | Inputs      | Outputs     | Description                                                                     |
|--------------------------------------|-------------|-------------|---------------------------------------------------------------------------------|
| **Function Entry** (`func.entry`)    | —           | Then (exec) | Start of a function: its parameters.                                            |
| **Call Pure Function** (`func.pure`) | —           | —           | Value of a pure function, computed where its results are read.                  |
| **Return** (`func.return`)           | Exec (exec) | —           | End of a function: its results, and for a macro the exit the call continues by. |
| **Call Function** (`func.call`)      | Exec (exec) | —           | Run a function of this graph or of a library graph.                             |

## Custom

| Node                             | Inputs      | Outputs     | Description                                              |
|----------------------------------|-------------|-------------|----------------------------------------------------------|
| **Custom Node** (`custom.call`)  | Exec (exec) | Then (exec) | Run the Lua of a custom node of this graph.              |
| **Custom Value** (`custom.pure`) | —           | —           | Compute the outputs of a pure custom node of this graph. |

## Lua

| Node                          | Inputs      | Outputs     | Description                                                       |
|-------------------------------|-------------|-------------|-------------------------------------------------------------------|
| **Lua Function** (`lua.call`) | Exec (exec) | Then (exec) | Run an annotated function of a Lua module.                        |
| **Lua Value** (`lua.pure`)    | —           | —           | Compute the results of a pure annotated function of a Lua module. |

## Constant

| Node                              | Inputs                  | Outputs            | Description                                                                        |
|-----------------------------------|-------------------------|--------------------|------------------------------------------------------------------------------------|
| **Self** (`value.self`)           | —                       | Result (entity)    | The entity running the script.                                                     |
| **Nil** (`value.nil`)             | —                       | Result (any)       | No value: clears a variable or a field.                                            |
| **Number** (`value.number`)       | Value (number) = 0      | Result (number)    | A number.                                                                          |
| **Integer** (`value.integer`)     | Value (integer) = 0     | Result (integer)   | An integer.                                                                        |
| **Boolean** (`value.boolean`)     | Value (boolean) = false | Result (boolean)   | A boolean.                                                                         |
| **String** (`value.string`)       | Value (text)            | Result (text)      | A string.                                                                          |
| **Vector 2** (`value.vector2`)    | Value (vector2)         | Result (vector2)   | A 2D vector.                                                                       |
| **Vector 3** (`value.vector3`)    | Value (vector3)         | Result (vector3)   | A 3D vector.                                                                       |
| **Color** (`value.color`)         | Value (colour)          | Result (colour)    | A colour.                                                                          |
| **Transform** (`value.transform`) | Value (transform)       | Result (transform) | A transform: position; rotation (radians); scale, three numbers each.              |
| **Matrix** (`value.matrix`)       | Value (matrix)          | Result (matrix)    | A 4×4 matrix: its 16 numbers, row after row.                                       |
| **Table** (`value.table`)         | Value (table)           | Result (table)     | A table: `a, b` is a list, `key = value` a field; text in quotes keeps its commas. |

## ui

| Node                               | Inputs | Outputs                                                                                                                                      | Description                                                                                                                                                                   |
|------------------------------------|--------|----------------------------------------------------------------------------------------------------------------------------------------------|-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **Widget Values** (`value.widget`) | —      | slider_value (number); row_index (integer); selected_index (integer); list_entity (entity); clicked_entity (entity); focused_entity (entity) | What the widget calling a handler gives it: the value of a slider, the row of a list to fill, the row selected (from 1), the list, the button clicked and the widget focused. |

## Variables

| Node                         | Inputs                   | Outputs                  | Description                           |
|------------------------------|--------------------------|--------------------------|---------------------------------------|
| **Get Variable** (`var.get`) | —                        | Value (any)              | Value of a graph variable.            |
| **Set Variable** (`var.set`) | Exec (exec); Value (any) | Then (exec); Value (any) | Change the value of a graph variable. |

## Math

| Node                                       | Inputs                                                             | Outputs          | Description                                                                    |
|--------------------------------------------|--------------------------------------------------------------------|------------------|--------------------------------------------------------------------------------|
| **Add** (`math.add`)                       | A (number) = 0; B (number) = 0                                     | Result (number)  | Add of two values.                                                             |
| **Subtract** (`math.subtract`)             | A (number) = 0; B (number) = 0                                     | Result (number)  | Subtract of two values.                                                        |
| **Multiply** (`math.multiply`)             | A (number) = 0; B (number) = 0                                     | Result (number)  | Multiply of two values.                                                        |
| **Divide** (`math.divide`)                 | A (number) = 0; B (number) = 0                                     | Result (number)  | Divide of two values.                                                          |
| **Modulo** (`math.modulo`)                 | A (number) = 0; B (number) = 0                                     | Result (number)  | Modulo of two values.                                                          |
| **Min** (`math.min`)                       | A (number) = 0; B (number) = 0                                     | Result (number)  | Min of two values.                                                             |
| **Max** (`math.max`)                       | A (number) = 0; B (number) = 0                                     | Result (number)  | Max of two values.                                                             |
| **Negate** (`math.negate`)                 | A (number) = 0                                                     | Result (number)  | Opposite of a number.                                                          |
| **Floor** (`math.floor`)                   | A (number) = 0                                                     | Result (integer) | Largest integer below a number.                                                |
| **Absolute** (`math.abs`)                  | A (number) = 0                                                     | Result (number)  | Absolute value of a number.                                                    |
| **Square Root** (`math.sqrt`)              | A (number) = 0                                                     | Result (number)  | Square root of a number.                                                       |
| **Ceil** (`math.ceil`)                     | A (number) = 0                                                     | Result (integer) | Smallest integer above a number.                                               |
| **Round** (`math.round`)                   | A (number) = 0                                                     | Result (integer) | Nearest integer, halves away from zero.                                        |
| **Sine** (`math.sin`)                      | A (number) = 0                                                     | Result (number)  | Sine of an angle in radians.                                                   |
| **Cosine** (`math.cos`)                    | A (number) = 0                                                     | Result (number)  | Cosine of an angle in radians.                                                 |
| **Tangent** (`math.tan`)                   | A (number) = 0                                                     | Result (number)  | Tangent of an angle in radians (tan).                                          |
| **Arc Sine** (`math.asin`)                 | A (number) = 0                                                     | Result (number)  | Angle in radians whose sine is the number (asin).                              |
| **Arc Cosine** (`math.acos`)               | A (number) = 0                                                     | Result (number)  | Angle in radians whose cosine is the number (acos).                            |
| **Arc Tangent** (`math.atan`)              | A (number) = 0                                                     | Result (number)  | Angle in radians whose tangent is the number (atan).                           |
| **Exponential** (`math.exp`)               | A (number) = 0                                                     | Result (number)  | e raised to a number (exp).                                                    |
| **Logarithm** (`math.log`)                 | A (number) = 0                                                     | Result (number)  | Natural logarithm of a number (log, ln).                                       |
| **Logarithm 10** (`math.log10`)            | A (number) = 0                                                     | Result (number)  | Base 10 logarithm of a number (log10).                                         |
| **Sign** (`math.sign`)                     | A (number) = 0                                                     | Result (number)  | -1, 0 or 1, the sign of a number.                                              |
| **To Degrees** (`math.degrees`)            | A (number) = 0                                                     | Result (number)  | An angle in radians, in degrees.                                               |
| **To Radians** (`math.radians`)            | A (number) = 0                                                     | Result (number)  | An angle in degrees, in radians.                                               |
| **Power** (`math.power`)                   | A (number) = 0; Exponent (number) = 2                              | Result (number)  | A number raised to a power (pow, square, cube).                                |
| **Square** (`math.square`)                 | A (number) = 0                                                     | Result (number)  | A number times itself (x², pow 2).                                             |
| **Logarithm Base** (`math.log_base`)       | A (number) = 1; Base (number) = 2                                  | Result (number)  | Logarithm of a number in a base (log).                                         |
| **Fraction** (`math.fraction`)             | A (number) = 0                                                     | Result (number)  | What a number holds above its floor (fract).                                   |
| **Distance** (`math.distance`)             | X1 (number) = 0; Y1 (number) = 0; X2 (number) = 0; Y2 (number) = 0 | Result (number)  | Distance between two points (X1, Y1) and (X2, Y2).                             |
| **Atan2** (`math.atan2`)                   | Y (number) = 0; X (number) = 1                                     | Result (number)  | Angle in radians of the direction (X, Y).                                      |
| **Clamp** (`math.clamp`)                   | Value (number) = 0; Min (number) = 0; Max (number) = 1             | Result (number)  | A number kept between a minimum and a maximum.                                 |
| **Lerp** (`math.lerp`)                     | A (number) = 0; B (number) = 1; Alpha (number) = 0                 | Result (number)  | From A to B by Alpha: A at 0, B at 1.                                          |
| **Pi** (`math.pi`)                         | —                                                                  | Result (number)  | Half a turn, in radians.                                                       |
| **Random** (`math.random`)                 | —                                                                  | Result (number)  | A number from 0 to 1 of the scene random stream, drawn where it is read.       |
| **Random Integer** (`math.random_integer`) | Min (integer) = 1; Max (integer) = 6                               | Result (integer) | An integer from Min to Max of the scene random stream, drawn where it is read. |

## Compare

| Node                                           | Inputs                         | Outputs          | Description                     |
|------------------------------------------------|--------------------------------|------------------|---------------------------------|
| **Equal** (`compare.equal`)                    | A (any) = 0; B (any) = 0       | Result (boolean) | Equal of two values.            |
| **Not Equal** (`compare.not_equal`)            | A (any) = 0; B (any) = 0       | Result (boolean) | Not Equal of two values.        |
| **Less** (`compare.less`)                      | A (number) = 0; B (number) = 0 | Result (boolean) | Less of two values.             |
| **Less or Equal** (`compare.less_equal`)       | A (number) = 0; B (number) = 0 | Result (boolean) | Less or Equal of two values.    |
| **Greater** (`compare.greater`)                | A (number) = 0; B (number) = 0 | Result (boolean) | Greater of two values.          |
| **Greater or Equal** (`compare.greater_equal`) | A (number) = 0; B (number) = 0 | Result (boolean) | Greater or Equal of two values. |

## Logic

| Node                             | Inputs                                               | Outputs          | Description                                        |
|----------------------------------|------------------------------------------------------|------------------|----------------------------------------------------|
| **And** (`logic.and`)            | A (boolean) = false; B (boolean) = false             | Result (boolean) | And of two values.                                 |
| **Or** (`logic.or`)              | A (boolean) = false; B (boolean) = false             | Result (boolean) | Or of two values.                                  |
| **Not** (`logic.not`)            | A (boolean) = false                                  | Result (boolean) | Opposite of a boolean.                             |
| **Select** (`logic.select`)      | Condition (boolean) = false; True (any); False (any) | Result (any)     | One of two values, depending on the condition.     |
| **Or Default** (`logic.default`) | Value (any); Default (any)                           | Result (any)     | The value, or the default when it is nil or false. |
| **Is Set** (`logic.is_set`)      | Value (any)                                          | Result (boolean) | Whether a value is not nil.                        |

## Text

| Node                                | Inputs                                                                                         | Outputs          | Description                                                                          |
|-------------------------------------|------------------------------------------------------------------------------------------------|------------------|--------------------------------------------------------------------------------------|
| **Concatenate** (`text.concat`)     | A (any); B (any)                                                                               | Result (text)    | Two values joined as text.                                                           |
| **Format** (`text.format`)          | Format (text) = %s; A (any), optional; B (any), optional; C (any), optional; D (any), optional | Result (text)    | Text with its `%s`, `%d`, `%.2f` replaced by the values, in order (`string.format`). |
| **Join Text** (`text.join`)         | A (text); B (text)                                                                             | Result (text)    | Two texts one after the other.                                                       |
| **Text Length** (`text.length`)     | Text (text)                                                                                    | Result (integer) | Number of bytes of a text.                                                           |
| **Split** (`text.split`)            | Text (text); Separator (text) = ,                                                              | Result (table)   | The parts of a text between the separators, as a list.                               |
| **To Number** (`text.to_number`)    | Text (text)                                                                                    | Result (number)  | Number a text spells, nil when it spells none.                                       |
| **To Text** (`text.to_text`)        | Value (any)                                                                                    | Result (text)    | Any value as text.                                                                   |
| **Contains Text** (`text.contains`) | Text (text); Search (text)                                                                     | Result (boolean) | Whether a text holds another, as written.                                            |
| **Substring** (`text.substring`)    | Text (text); First (integer) = 1; Last (integer) = -1                                          | Result (text)    | The characters of a text from First to Last, from 1; negative counts from the end.   |
| **Upper Case** (`text.upper`)       | Text (text)                                                                                    | Result (text)    | A text in capitals.                                                                  |
| **Lower Case** (`text.lower`)       | Text (text)                                                                                    | Result (text)    | A text in small letters.                                                             |

## Table

| Node                                | Inputs                                             | Outputs          | Description                                                                             |
|-------------------------------------|----------------------------------------------------|------------------|-----------------------------------------------------------------------------------------|
| **Get Field** (`table.get`)         | Table (table); Key (any)                           | Result (any)     | Value of a key of a table, nil when it has none.                                        |
| **Has Key** (`table.has_key`)       | Table (table); Key (any)                           | Result (boolean) | Whether a table holds a value at a key.                                                 |
| **Get Item** (`table.get_item`)     | List (table); Index (integer) = 1                  | Result (any)     | Item of a list at an index, from 1.                                                     |
| **List Length** (`table.length`)    | List (table)                                       | Result (integer) | Number of items of a list.                                                              |
| **Contains** (`table.contains`)     | List (table); Value (any)                          | Result (boolean) | Whether a list holds a value.                                                           |
| **Make List** (`table.make_list`)   | —                                                  | Result (table)   | A new list of the values given, in order; its number of items is a setting of the node. |
| **Break List** (`table.break_list`) | List (table)                                       | —                | The first items of a list, one per output; their number is a setting of the node.       |
| **Set Field** (`table.set`)         | Exec (exec); Table (table); Key (any); Value (any) | Then (exec)      | Change the value of a key of a table.                                                   |
| **Add Item** (`table.append`)       | Exec (exec); List (table); Value (any)             | Then (exec)      | Add a value at the end of a list.                                                       |
| **Remove Item** (`table.remove`)    | Exec (exec); List (table); Index (integer) = 1     | Then (exec)      | Remove the item of a list at an index, from 1.                                          |

## Vector

| Node                                              | Inputs                                         | Outputs                            | Description                                                             |
|---------------------------------------------------|------------------------------------------------|------------------------------------|-------------------------------------------------------------------------|
| **Make Vector 2** (`math.make_vector2`)           | X (number) = 0; Y (number) = 0                 | Result (vector2)                   | A 2D vector from its components.                                        |
| **Make Vector 3** (`math.make_vector3`)           | X (number) = 0; Y (number) = 0; Z (number) = 0 | Result (vector3)                   | A 3D vector from its components.                                        |
| **Add Vector 2** (`math.vector2_add`)             | A (vector2); B (vector2)                       | Result (vector2)                   | Sum of two vectors, component by component.                             |
| **Subtract Vector 2** (`math.vector2_subtract`)   | A (vector2); B (vector2)                       | Result (vector2)                   | Difference A − B of two vectors: the vector from B to A.                |
| **Scale Vector 2** (`math.vector2_scale`)         | A (vector2); Factor (number) = 1               | Result (vector2)                   | A vector times a number.                                                |
| **Dot Vector 2** (`math.vector2_dot`)             | A (vector2); B (vector2)                       | Result (number)                    | Dot product of two vectors.                                             |
| **Length of Vector 2** (`math.vector2_length`)    | A (vector2)                                    | Result (number)                    | Length of a vector.                                                     |
| **Normalize Vector 2** (`math.vector2_normalize`) | A (vector2)                                    | Result (vector2)                   | The vector of length 1 in the same direction, zero for the zero vector. |
| **Add Vector 3** (`math.vector3_add`)             | A (vector3); B (vector3)                       | Result (vector3)                   | Sum of two vectors, component by component.                             |
| **Subtract Vector 3** (`math.vector3_subtract`)   | A (vector3); B (vector3)                       | Result (vector3)                   | Difference A − B of two vectors: the vector from B to A.                |
| **Scale Vector 3** (`math.vector3_scale`)         | A (vector3); Factor (number) = 1               | Result (vector3)                   | A vector times a number.                                                |
| **Dot Vector 3** (`math.vector3_dot`)             | A (vector3); B (vector3)                       | Result (number)                    | Dot product of two vectors.                                             |
| **Length of Vector 3** (`math.vector3_length`)    | A (vector3)                                    | Result (number)                    | Length of a vector.                                                     |
| **Normalize Vector 3** (`math.vector3_normalize`) | A (vector3)                                    | Result (vector3)                   | The vector of length 1 in the same direction, zero for the zero vector. |
| **Cross Vector 3** (`math.vector3_cross`)         | A (vector3); B (vector3)                       | Result (vector3)                   | Cross product A × B: perpendicular to both, by the right-hand rule.     |
| **Break Vector 2** (`math.break_vector2`)         | Value (vector2)                                | X (number); Y (number)             | Components of the value.                                                |
| **Break Vector 3** (`math.break_vector3`)         | Value (vector3)                                | X (number); Y (number); Z (number) | Components of the value.                                                |

## Color

| Node                                 | Inputs                                                         | Outputs                                        | Description                                  |
|--------------------------------------|----------------------------------------------------------------|------------------------------------------------|----------------------------------------------|
| **Make Color** (`math.make_color`)   | R (number) = 1; G (number) = 1; B (number) = 1; A (number) = 1 | Result (colour)                                | A colour from its channels, between 0 and 1. |
| **Break Color** (`math.break_color`) | Value (colour)                                                 | R (number); G (number); B (number); A (number) | Components of the value.                     |

## transform

| Node                                          | Inputs                                                            | Outputs                                                 | Description                                                                  |
|-----------------------------------------------|-------------------------------------------------------------------|---------------------------------------------------------|------------------------------------------------------------------------------|
| **Get Transform** (`transform.get_transform`) | Entity (entity)                                                   | Result (transform)                                      | Local position, rotation (radians) and scale of an entity, as one transform. |
| **Set Transform** (`transform.set_transform`) | Exec (exec); Entity (entity); Transform (transform)               | Then (exec)                                             | Set the local position, rotation and scale of an entity from a transform.    |
| **Make Transform** (`transform.make`)         | Position (vector3); Rotation (vector3); Scale (vector3) = 1, 1, 1 | Result (transform)                                      | A transform from its position, rotation (radians) and scale.                 |
| **Break Transform** (`transform.break`)       | Transform (transform)                                             | Position (vector3); Rotation (vector3); Scale (vector3) | Position, rotation (radians) and scale of a transform.                       |

## Matrix

| Node                                                   | Inputs                                                   | Outputs          | Description                                                                               |
|--------------------------------------------------------|----------------------------------------------------------|------------------|-------------------------------------------------------------------------------------------|
| **Identity Matrix** (`matrix.identity`)                | —                                                        | Result (matrix)  | The 4×4 matrix that changes nothing.                                                      |
| **Transform Matrix** (`matrix.from_transform`)         | Transform (transform)                                    | Result (matrix)  | Matrix of a transform: translation × rotation Z × Y × X × scale, as the engine builds it. |
| **Multiply Matrices** (`matrix.multiply`)              | A (matrix); B (matrix)                                   | Result (matrix)  | A × B: B applied first, then A (matrix product).                                          |
| **Transpose** (`matrix.transpose`)                     | Matrix (matrix)                                          | Result (matrix)  | Rows and columns of a matrix swapped.                                                     |
| **Inverse** (`matrix.inverse`)                         | Matrix (matrix)                                          | Result (matrix)  | The matrix that undoes a matrix; nil when it has none (determinant 0).                    |
| **Transform Point** (`matrix.transform_point`)         | Matrix (matrix); Point (vector3)                         | Result (vector3) | A point moved by a matrix, its translation included.                                      |
| **Transform Direction** (`matrix.transform_direction`) | Matrix (matrix); Direction (vector3)                     | Result (vector3) | A direction turned and scaled by a matrix, without its translation.                       |
| **Get Element** (`matrix.get_element`)                 | Matrix (matrix); Row (integer) = 1; Column (integer) = 1 | Result (number)  | Number of a matrix at a row and a column, from 1.                                         |
