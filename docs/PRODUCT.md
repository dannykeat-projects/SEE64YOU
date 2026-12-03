# SEE64YOU product scope

SEE64YOU is an offline source editor for the Commodore 64 Ultimate. Write a file in Editor, save it, and return to BASIC. To put it online, launch Publisher separately. Open the published URL in a compatible external 8TML reader.

| Launch | Purpose |
| --- | --- |
| `SEE64YOU.PRG` | Create, edit and save local files. Editing works offline without credentials. |
| `S64CFG.PRG` | Import a dedicated publishing key, review the destination and HTTP policy, and save settings. |
| `S64PUB.PRG` | Select saved source and a remote path, check the destination, and confirm creation or replacement. |

## Source formats

File → New offers three formats in the same editor. Each shares the buffer, undo history, search, manual Save and recovery handling.

| Choice | Initial content | Filename and editing |
| --- | --- | --- |
| 1 · 8TML document | Editable `8tml: 1` header and body | Defaults to `.8tml`. Header validation and formatting shortcuts apply. Unknown metadata and markup survive editing. |
| 2 · 8SS stylesheet | Empty | Defaults to `.8ss`. Edit stylesheet source literally. |
| 3 · Plain text | Empty | Defaults to `.txt`. An explicitly entered safe suffix such as `.md`, `.ini` or `.csv` is retained. |

All three accept ASCII text up to 61,440 bytes. The codec normalizes CR and CRLF to LF. Open uses the exact filename. Save As validates the destination type before replacement. A recovery copy such as `page.8tml.bak` keeps its underlying type and requires Save As to a normal filename. [Editor and recovery guide](EDITOR.md)

## Publishing

Publisher reads `.8tml`, `.8ss` and `.txt` from the selected volume's `SEE64YOU/docs/` folder. To publish literal text from another safe suffix, save a copy as `.txt`. Each server controls its accepted types and size limit. The 40×25 interface supports local selection, remote browsing, typed names and explicit confirmation. Another writer can change the destination between the existence check and the upload. After an uncertain result, inspect the remote file before trying again. [Publisher guide](PUBLISHER.md)

The native client uses the supported operations of publishing API 1 over plain HTTP on UCI Network target `$03`. A dedicated key authenticates the request. Uploaded content is public and travels unencrypted. Provision keys through the server's HTTPS account interface. [Wire protocol and limits](PROTOCOL.md)

## Product boundaries

Reading and rendering belong to external 8TML browsers. Publisher operates on one selected local file and remote target at a time. Remote editing, deletion, account administration, HTML conversion and legacy CMS services are outside the shipping workflow.

The ten-file package targets one storage root per build. Release checks cover manifests, Editor overlay fit, at least 1,024 bytes of launcher and Publisher headroom, and restoration of files and machine state after use. Hardware receipts identify the exact package and checks performed. [Runtime](C64U-RUNTIME.md) · [Release acceptance](C64U-RELEASE-HANDOVER.md) · [Work queue](../todo.md)
