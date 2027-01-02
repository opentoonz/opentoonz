# Motion Presets

Open **Windows → Motion Presets**. Select drawing columns, cells or stage objects, move to the start frame, then double-click a preset or choose **Apply**. With no selection the current object is used. Try Bounce on two columns at different heights. Each object moves relative to its own position. Fly-ins end at the starting position.

The 11 included presets write ordinary transform keys. Scale changes use ratios. OpenToonz asks before replacing keys in affected ranges. Cancel leaves the keys and redo history intact. One Undo reverses the whole application. Locked columns, cycled curves and expression or file segments in the affected range are skipped.

To reuse a motion, make the source object current. Select the first and last keys in the Xsheet and choose **Xsheet → Save Keys as Motion Preset** or **Save Selection as Preset** in the panel. One selected key captures through the last key. Without selected keys the entire animation is considered. Each saved channel needs at least two keys with different values.

Stock files live in `library/motionpresets` under the stuff folder. User files go in its `user` subfolder. Only user presets can be deleted from the panel. Older eight-field .tnzmotion rows default to step one. Stepped channels use an additional field marked by the steps attribute. Files using unsupported channels such as rotx or roty are shown as unavailable.

## Verification

Configure with `-DBUILD_MOTIONPRESET_TESTS=ON`, build `motionpreset_test` and run it with the stock directory as its argument.

In the UI, undo an edit, then try applying to a locked column and to a sound-only selection. Verify Redo still works and the current drawing is unchanged. Repeat with a cancelled replacement. Apply to two columns, undo and redo once, then save and reopen the scene and compare the keys.
