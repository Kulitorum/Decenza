# custom-widget-image Specification

## Purpose

Let a Custom layout widget show a picture the user chose, such as a roastery logo in the status bar.

## Requirements

### Requirement: A Custom widget can show an image
The Custom widget editor SHALL let the user choose an image file (PNG, JPEG, WebP or SVG) with the platform's file picker, in the app and in the web client. The image SHALL be part of the editor's draft and SHALL be stored only when the user saves. A widget SHALL have an icon or an image, not both.

#### Scenario: Choosing and saving an image
- **WHEN** the user chooses an image and saves
- **THEN** the widget SHALL show the image on every connected client

#### Scenario: Cancelling
- **WHEN** the user chooses an image and closes the editor without saving
- **THEN** the widget SHALL be unchanged

#### Scenario: Icon and image replace each other
- **WHEN** a widget has an image and the user picks an icon, or has an icon and the user chooses an image
- **THEN** the newer choice SHALL replace the other

#### Scenario: A file that is not an image
- **WHEN** the chosen file cannot be read as an image
- **THEN** the editor SHALL say so and keep the draft as it was

### Requirement: The image keeps its appearance
The image SHALL keep its shape, colors and transparency. In a bar its height SHALL follow the bar's height and its width SHALL follow its shape. In a center zone it SHALL take the icon's place above the text.

#### Scenario: Transparent logo in the status bar
- **WHEN** a transparent PNG is shown in the status bar
- **THEN** it SHALL fit the bar's height without cropping or stretching, with the bar visible behind it

### Requirement: Text is optional with an image
A Custom widget with an image SHALL be allowed to have no text. Its accessible name SHALL then still be non-empty.

#### Scenario: Logo alone
- **WHEN** the user saves a widget with an image and no text
- **THEN** only the image SHALL be shown

### Requirement: The image is stored in the layout
The host SHALL reduce the image to at most 960×240 pixels and 48 KB and SHALL store it in the widget's layout properties. It SHALL NOT be added to the screensaver's pictures.

#### Scenario: Settings export
- **WHEN** settings are exported and imported on another device
- **THEN** the widget SHALL show its image there

#### Scenario: Layout is full
- **WHEN** saving an image would take the layout over its size limit
- **THEN** the save SHALL be refused with a message that the layout has no room for the image

#### Scenario: Applying a saved widget to a full layout
- **WHEN** applying a library entry would take the layout over its size limit
- **THEN** it SHALL be refused with that message and the layout SHALL be unchanged
