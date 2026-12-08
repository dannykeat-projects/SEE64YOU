# Publisher controls and workflow

Save and exit Editor before independently launching `S64PUB.PRG`. Key setup is in [Installation](INSTALL.md); signing, transport and limits are in [Protocol](PROTOCOL.md).

## Home controls

| Key | Action |
| --- | --- |
| 1 | Choose source |
| 2 | Choose target |
| 3 | Review & publish |
| 4 | Test connection |
| R | Reload Settings |
| 0 / RUN/STOP | Exit to BASIC |

Use the numbered keys or point at a highlighted button with a 1351-compatible mouse and click the left button. File rows, page controls and the final Confirm and Cancel buttons use the same actions as the keyboard. Release the button before clicking on the next screen. Type filenames with the keyboard. Local browsing stays in `SEE64YOU/docs/`.

## Select source and target

The local and server file browsers show six rows per page. Use **1–6** to select a row, **7** to type a name, **8/9** to change pages or **0** to go back. Long paths may appear shortened on screen.

Publisher lists `.8tml`, `.8ss` and `.txt` source in `SEE64YOU/docs/`, case-insensitively. Type the complete filename for 8SS or text; an extensionless name retains the `.8tml` convenience. 8SS and text load as literal source without an 8TML header. Other safe Editor suffixes, such as `.md` and `.ini`, remain local; use Save As `.txt` to publish their literal text. Server acceptance of remote types is endpoint-specific.

Publisher never creates the document folder. Follow [upgrade instructions](INSTALL.md) before moving sources from alpha.6's root layout. Settings/program/recovery files are filtered out. Press RUN/STOP during enumeration to cancel. A page change starts a fresh scan. Other keys leave the displayed page in place.

Choose source suggests the local filename as the target when it is valid for publishing. Choose target offers **1 Type name** or **2 Browse server**. Typing sets the target immediately and needs no connection. Browsing uses the authenticated standard list. Manual entry remains available if listing fails. Paging repeats a bounded list request and can reflect concurrent server changes.

## Confirm publication

Press **3** to check limits and existing names. Review local source, endpoint and remote target, then **1** confirms create/replacement or **0** cancels. API 1 cannot prevent competing writes between checking existence and replacement. HTTP uploads are public and unencrypted.

A confirmed upload displays `PUBLISHED` and the URL returned by the server. A return to the home screen with an error is not confirmation. The home screen displays up to 80 characters of status across its bottom three rows. On a server, network or protocol failure, read the operation and any HTTP status, server error code and explanation. Press a key to return. Use **Choose target → Browse server** to check the target name after a failure. The local source stays on disk. Inspect remote content before retrying an uncertain upload; writes are never automatically retried. Publisher has no page/post categories, draft visibility, deletion or remote editing.

A server may add its own stylesheet line to the served 8TML header. Inspect any returned warning when comparing local and public source. Use an external reader to follow links and check stylesheet rendering. [Protocol](PROTOCOL.md) · [Acceptance queue](../todo.md)
