# LanguageOne Complete Guide

## Features

### Language Switch
Quickly switch between two languages, supports 11 languages.

### Comment Translation
Translate blueprint node comments, supports selected nodes or entire graph.

### Asset Translation
Translate text content in various UE assets.

---

## Basic Usage

### Switch Editor Language

**Shortcut:** `Alt + Q`

**Steps:**
1. Open `Edit > Editor Preferences > Plugins > LanguageOne`
2. Select "Target Language" (e.g., Chinese Simplified)
3. Press `Alt + Q` to switch
4. Press again to switch back

**Supported Languages:**
- Chinese (Simplified/Traditional)
- English, Japanese, Korean
- German, French, Spanish, Russian
- Portuguese, Italian

---

### Translate Asset Content

**Feature:** Batch translate the text in assets in the **Asset Translation panel** and see the result for each asset.

**Supported Asset Types:**
- **String Table** - Translate all string entries
- **Data Table** - Translate text fields
- **Widget Blueprint** - Translate UI widget text
- **Blueprint** - Translate variable descriptions and categories (except the engine's default "Default" category), function comments, node comments
- Material, Texture, Mesh and other assets are **not supported**: they are marked "Unsupported" in the list and never processed

**Opening the panel:**
- Menu `Tools > Asset Translation`
- Or select assets in the Content Browser (multi-select supported) → right-click → "Asset Translation | 资产翻译"; the selection appears in the panel's list
- The panel is a dockable tab. You can also drag assets from the Content Browser into the list, or use "Add" at the top left to add the current selection

**What the panel shows:**
- **How to translate**: pick the target language and the translation service right in the panel; free services can fall back automatically. These are the plugin settings themselves. If the service needs a key that is not filled in yet, the panel says so and Translate is disabled
- **Status bar**: the result of the current operation (progress while translating, counted in text entries returned), and Succeeded / Failed / Unsupported filters that stay on after an operation
- **Asset list**: status, name, type and this run's result for each asset; double-click opens the asset, right-click shows it in the Content Browser or removes it, Delete removes it too
- **Entries**: select an asset to list each of its texts below: where it is (e.g. `Row.Field`), the original, and the translation or why it failed, optionally failed only; right-click to copy. The splitter can be dragged
- **Banner**: why everything failed; a reminder with a save button when assets are changed but not saved; how many are still unsaved when saving did not finish

**Available Operations:**

| Button | Function |
|--------|----------|
| **Translate N assets** | Translates every supported asset again from the original; existing translations are replaced |
| **Retranslate Failed (n)** | Shown when some assets had failures: translates those assets again, all of their text |
| **Restore** | Removes the translation and restores the original; untranslated text is left alone and no requests are sent |
| **More → Clear Original…** | Keeps the translation only and deletes the original (cannot be undone; asks first) |

A translation cannot be cancelled once started: all requests are sent when you click Translate.

> The plugin cannot reliably tell whether a piece of text was translated before, so Translate skips nothing: it always translates again from the original.

**Technical Details:**
- **Bilingual Format**: Uses `Translation\n---\nOriginal` format (translation above or below, as set in settings)
- **Data Table** auto-detects `FText` fields and `FString` fields containing `text`, `desc`, `comment` keywords
- **Widget Blueprint** supports `UTextBlock`, `UEditableText`, `UButton`, `UCheckBox`, etc.
- **Blueprint** uses safe metadata access, avoiding crashes with special blueprint types like ControlRig

---

### Translate Blueprint Comments

**Shortcut:** `Alt + E`

#### Method 1: Translate Selected Nodes
1. Select nodes in blueprint editor
2. Press `Alt + E`
3. Selected nodes' comments are translated
4. Press `Alt + E` again to restore

#### Method 2: Translate Entire Graph
1. Open blueprint editor
2. **Don't select any nodes**
3. Press `Alt + E`
4. All nodes with comments are translated

#### Restore Function
- Press `Alt + E` again to restore original
- Toggle between translation/original repeatedly

---

## Translation Settings

**Open Settings:** `Edit > Editor Preferences > Plugins > LanguageOne`

### Translation Service

**Free Services (Recommended, No Setup):**
- **Microsoft Bing Translator** - Recommended by default, high quality, fast, works in and outside China
- **Tencent TranSmart** - No key, fast in China
- **Google Translate** - Classic service, stable quality (may be limited in China)
- **MyMemory Translator** - Backup option, no API key required. Free services fall back in this order, and the setting can be turned off.

**API Services (Setup Required):**
- **Baidu Translation** - Free 2M chars/month
- **Google API** - Paid, best quality
- **Custom API** - Use your own service

### Translation Options

**Comment Translation:**
| Option | Description | Recommended |
|--------|-------------|:-----------:|
| Translation Service | Choose translation service | Microsoft Bing |
| Translate To | Target language | As needed |
| Translation Above | Translation position (original always preserved) | Personal preference |

**Asset Translation:**
| Option | Description | Recommended |
|--------|-------------|:-----------:|
| Confirm Before Translation | Show confirmation dialog before batch translation | Personal preference |
| Verbose Logging | Show detailed translation logs | On |

**Important Notes:**
- Since v1.4, asset translation preserves original text by default (using zero-width character markers), allowing display toggle or restoration anytime
- To permanently delete original text, use the "Clear Original" button in the tool window
- **Manual save required (Ctrl+S)** after translation, plugin does not auto-save assets
- Operations are locked during processing to prevent state corruption

### Translation Result Examples

**Translation Below (Default):**
```
Original English comment
---
翻译后的中文注释
```

**Translation Above (Setting Enabled):**
```
翻译后的中文注释
---
Original English comment
```

**After Clearing Original (Permanent):**
```
翻译后的中文注释
```

**Technical Notes:**
- `---` is the separator the plugin uses to tell the translation from the original
- Whether the translation goes above or below is set by the "Position" setting
- Use "Restore" button to revert to pure original text
- Use "Clear Original" button to permanently delete original markers

---

## API Configuration (Optional)

### Baidu Translation (Recommended)

**Advantages:** Large free tier (2M chars/month), good quality, fast

**Steps:**
1. Visit [Baidu Translation Platform](https://fanyi-api.baidu.com/)
2. Register and login
3. Create application (General Text Translation)
4. Copy **APP ID** and **Secret Key**
5. Paste in plugin settings

### Google Translation API

**Advantages:** Best quality

**Steps:**
1. Visit [Google Cloud Console](https://console.cloud.google.com/)
2. Create project and enable Translation API
3. Create API key
4. Paste in plugin settings

### Where keys are stored

Settings, keys included, live only in your own `Saved/Config/WindowsEditor/EditorPerProjectUserSettings.ini`. They never go into the project's `Config` folder or source control. Version 1.7 and earlier wrote them into the project's `Config/DefaultEditorPerProjectUserSettings.ini`; on startup the plugin now moves that section into your own config, removes it from the project file and shows a notification. If the file is read-only (not checked out), nothing is changed and the notification says how to fix it by hand. If the file was ever committed, reset the keys with the provider.

### Custom API

**Requirements:**
- POST request
- Request: `{"text": "...", "target_lang": "..."}`
- Response: `{"translated_text": "..."}`
- Optional: `Authorization: Bearer YOUR_KEY`

---

## Tips & Tricks

### 1. Quick Translate Entire Blueprint
Open blueprint → Press `Alt + E` directly → Done

### 2. Translate Specific Nodes
Ctrl + Click to select nodes → `Alt + E`

### 3. Compare with Original
Translation automatically preserves original → View side by side

### 4. Batch Restore Comments
Select translated nodes → `Alt + E` → Restore

### 5. Translate String Table
Select String Table in Content Browser → Right-click → "Asset Translation"

### 6. Batch Translate Multiple Assets
Ctrl + Click to select multiple assets in Content Browser → Right-click → "Asset Translation"

### 7. Translate Sample Projects
Can translate UE official sample assets to help understand examples

### 8. Customize Shortcuts
`Edit > Editor Preferences > Keyboard Shortcuts > Search LanguageOne`

### 9. Asset Translation Panel
Open it from `Tools > Asset Translation`; it docks like any editor tab and keeps the result of the last operation for each asset

### 10. See Why Something Failed
Each asset's row shows how many entries were translated or failed; hover it for the failure reason

### 11. Restore Only Restores
Restore never translates: entries without a translation are left as they are

### 12. Safe Use of Clear Original
"Clear Original" button permanently deletes original markers:
- **Dangerous Operation**: Irreversible, use with caution
- Confirm translation quality before use
- Suitable for final release cleanup to reduce file size
- A confirmation dialog appears on click

---

## FAQ

**Q: Shortcuts not working?**
- Restart editor
- Check output log to confirm plugin loaded
- Check for shortcut conflicts

**Q: Not detecting selected nodes?**
- Normal! Without selection, it translates the entire graph
- To translate specific nodes, select them first

**Q: Translation failed?**
- Check network connection
- Switch to another translation service
- Check output log for error details

**Q: Are free services limited?**
- Yes, but enough for normal use
- If limited, switch to another free service
- Or configure Baidu API (free 2M chars/month)

**Q: Translation quality poor?**
- Try different translation services
- Configure Google API (best quality)
- Keep original for reference

**Q: Can't restore after asset translation?**
- Translation keeps the original text
- Restore anytime with the "Restore" button in the Asset Translation panel
- Only irreversible after using "Clear Original" function
- Recommend version control for important assets

**Q: Which assets support translation?**
- String Table (string tables)
- Data Table (text fields)
- Widget Blueprint (UI widget text)
- Blueprint (variable descriptions, comments)

**Q: Will original text show in-game after translation?**
- Yes. Translated text is "translation + separator + original", and the game shows all of it
- The "Position" setting decides whether the translation is above or below
- To keep only the translation before release, use "Clear Original" (cannot be undone)

**Q: How are unsupported assets handled?**
- They stay in the list marked "Unsupported" and are skipped by Translate, Restore and Clear Original
- "Add → Remove unsupported assets" takes them out of the list
- Unsupported types include Material, Texture, Mesh, Sound and other assets without translatable text

---

## Version History

### v1.8 (Current)

**✨ New**
- Asset translation is now a dockable panel (Tools menu or right-click): pick the language and service in the panel, see the translation and any failure reason per asset and per text, and retry only the failed ones
- Clear Original now supports Blueprints and Widget Blueprints (previously String Tables and Data Tables only)

**🔧 Improved**
- Settings, API keys included, are saved only in your own Saved config, never in the project's Config; settings written there by older versions are moved out at startup with a notice
- Interface text follows the editor language and shows one language only; after switching with Alt+Q, the Asset Translation panel and the plugin settings page follow right away
- Plugin settings categories are no longer split into a Chinese and an English level

**🐛 Fixed**
- Widget Blueprint translation used to report success without writing any text; it now writes the translations
- Blueprints no longer translate the engine's default variable category "Default"
- Data Table, Blueprint and Widget Blueprint translation could crash by touching data that was already gone; translated assets are now marked as modified
- Restore no longer translates text that had not been translated yet; String Tables no longer keep empty metadata after Restore or Clear Original

### v1.7

**🔧 Improved**
- UE 5.9 support

### v1.6

**✨ New**
- New free service: Tencent TranSmart
- Free services fall back automatically on failure (Bing → Tencent → Google → MyMemory), can be turned off in settings; unreachable services are paused for 5 minutes

**🔧 Improved**
- Microsoft Edge free translation was shut down; switched to the Microsoft Bing web translator, which works both inside and outside mainland China
- Free service errors now include the service name and HTTP status code; paid service failures include a suggestion
- UE 5.8 support

**🐛 Fixed**
- Bilingual text no longer contains zero-width characters, fixing boxes around the original text with some fonts (old format can still be restored)

### v1.5

**🔧 Improved**
- Comment translation shortcut changed from `Ctrl+T` to `Alt+E` to avoid conflicts

**🐛 Fixed**
- Translating selected Blueprint nodes no longer translates the whole graph

### v1.4

**✨ New**
- Brand new Asset Translation Tool window with batch processing
- Smart "Translate/Toggle" button auto-selects operation based on asset state
- New "Restore" and "Clear Original" functions for flexible translation management

**🔧 Improved**
- Integrated progress bar with real-time result display
- Optimized interface layout with clearer information display
- Improved translation status detection with real-time updates
- Optimized mixed state handling (process translated and untranslated assets together)
- Use zero-width characters to mark original text, more standardized format
- Enhanced documentation with new usage tips
- **Dropped support for UE 4.x (4.26/4.27) and UE 5.0** due to maintenance complexity. Please use older versions if needed. Only UE 5.1+ is supported.

### v1.3

**🔧 Improved**
- Fixed API issues
- Changed default API

### v1.2

**🔧 Improved**
- Blueprint comment translation
- 3 free translation services
- 11 editor language support
- Smart restore function
- Translate entire graph support

### v1.1

**🔧 Improved**
- Improved language switch stability
- UE5.7 compatibility fix

### v1.0

**🔧 Improved**
- Initial release
- Chinese-English language switch

---

<div align="center">

**Issues:** [GitHub Issues](https://github.com/AniBullet/language-one/issues)

**Open Source · Contributions Welcome ·**

</div>
