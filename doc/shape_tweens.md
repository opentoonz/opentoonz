# Shape tweens

A shape tween generates the inbetweens of two Toonz Vector drawings live, with
the same interpolation as the **Inbetween** command. They are not stored as
drawings: editing either key updates them. The drawing files are unchanged, and
the tween is saved in the scene.

## Creating a tween

1. Draw key A, and key B on a later frame of the same column and level. The
   frames between them hold A.
2. Select any cell holding A and choose **Xsheet > Create Shape Tween** (also in
   **Cells > Shape Tween** and the cell's right-click menu).

| Cell | Glyph | Shows |
| --- | --- | --- |
| Key A | ordinary drawing cell | drawing A |
| Inbetween frame | chevron | its own inbetween |
| Hold frame | line | the previous frame |
| Broken range | marks in the error color | drawing A (the tween is skipped) |

A range is broken when it no longer holds one drawing followed by another of the
same level. Nothing is deleted: restore the cells (or undo) and it works again.

## How inbetweens are made

As with the Inbetween command, stroke 1 of A becomes stroke 1 of B, stroke 2
becomes stroke 2, and so on: draw both keys in the same stroke order. Strokes
past the smaller count are left out of the inbetweens, and fills are found
again on each inbetween and take the keys' colors.

## Timing and settings

- **Set as hold frame** / **Set as inbetween frame** change the selected cells.
  Hold frames don't change the shape of the other inbetweens.
- **Reframe on 1's** / **2's** / **3's** / **4's** on cells inside a tween (up to
  key B's first cell) set an inbetween frame every 1 to 4 frames for the whole
  range. Unlike on drawings, the tween keeps its length. Reframe refuses a selection that
  holds a tween and other cells, and whole columns with a tween, since it would
  collapse the tween.
- **Shape Tween Settings...** sets the easing: Linear, Ease in, Ease out,
  or Ease in and out. It also sets whether the tween retains stroke
  connections. New tweens start with the value in **Preferences > Vector**,
  and the scene saves each tween's setting.

## Editing

- Using a drawing tool on an inbetween or hold frame asks to convert the frame:
  it becomes a new drawing of the level, a key splitting the tween in two.
  **Convert inbetween to drawing** does the same for all the selected cells
  at once: each pose gets its own drawing, which its holds share.
- Inserting or removing cells inside a range stretches or shrinks the tween.
- Copying a whole range (from A's first cell to the row before B) pastes the
  tween with it; part of a range pastes as holds of A. Pasting or dropping
  cells over a whole range replaces its tween. **Paste as Drawings** bakes each
  copied inbetween into a new drawing.

## Limits

- Toonz Vector levels only; both keys from the same level.
- Exports which write cells rather than images (XDTS, Export Xsheet to PDF) see
  the tween's cells as holds of drawing A.
- In the viewport, a tween cell under a Plastic mesh is shown undeformed; renders
  deform it.
- A drawing tool's frame range mode edits drawings, including a tween's keys.

## Scripting

`scene.createShapeTween(row, col)`, `removeShapeTween(row, col)` and
`getShapeTweenFrame(row, col)`. Rows and columns start at 0.
