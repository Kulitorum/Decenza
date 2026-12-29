# Custom widget text

Add or edit a **Custom** widget in Settings → Layout.

## Editing

Type plain text and use the toolbar to format a selection or change the style for new text. Use a line break for another line and the alignment buttons for the entire widget. Typed HTML tags appear literally. The [editor](../qml/components/layout/CustomEditorPopup.qml) saves formatted segments and the [formatter](../src/core/documentformatter.cpp) generates the display markup.

Tap a variable chip to insert a live value at the cursor. For example, insert `%TIME%` for a clock or make `%TEMP%` bold for a temperature readout. Temperature follows the selected display unit, so avoid a fixed unit suffix.

The preview uses sample values. Check the saved widget on the idle page for live readings, connection icons and sizing. [CustomItem.substituteVariables](../qml/components/layout/items/CustomItem.qml) defines the supported placeholders.

## Actions

Choose an action to turn the widget into a button. For example, pair a temperature readout with the settings action. See [layout gestures](layout.md#adding-widgets) for long presses and double taps.
