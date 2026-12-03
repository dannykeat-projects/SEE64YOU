# Standard 8TML publishing protocol

The independent Publisher implements the signed HTTP subset of the **8TML publishing API 1 test draft**, originally pinned on 26 October 2026. The [current T8wn reference](https://t8wn.com/8tml/reference/publishing-api/) still labels the API a test draft. It also documents remote deletion and a separate HTTPS route, including proxy use. Publisher supports status, challenge, list and put over signed HTTP. The API has no authenticated source download operation. Independent-server interoperability is a separate acceptance gate.

## Credentials and transport

Settings imports `8TML.KEY` from the selected application's folder. It contains ASCII `8tml-publish: 1`, `url:`, `id:` and a 64-hex-digit `key:`. Unknown fields are ignored; malformed, duplicate or missing required fields are rejected. Import replaces all three fields together and enables HTTP by default. The secret is never displayed. Save validates temporary and final configuration readback; failed final rename can leave the complete temporary record for recovery.

A standard destination is explicitly tagged in the existing configuration record. Its otherwise unused relay field holds the key ID; legacy destinations are never silently treated as standard credentials. Existing local documents and legacy configuration are not rewritten by importing a key until the user saves.

Direct transport uses UCI Network `$03`, HTTP/1.0 and HMAC-SHA256. Source is unencrypted and uploaded files are public. HTTP is enabled on key import and may be blocked in Settings before saving. HTTPS credentials can be retained but the native transport refuses HTTPS without downgrading it. Provision and revoke credentials through the independent server's HTTPS interface.

## Requests

- `GET ?op=status`: require API 1, supported HMAC authentication and a valid advertised maximum size.
- `POST ?op=challenge&id=ID`: empty body, a fresh single-use 32-hex challenge.
- `POST ?op=list&id=ID&size=0&c=CHALLENGE`: send the 64-digit signature as the entire body, then scan bounded `file: SIZE NAME` lines for the chosen path.
- `POST ?op=put&id=ID&name=NAME&size=N&c=CHALLENGE`: exactly N source bytes followed by 64 lowercase signature digits; `Content-Length` is N+64.

The signed bytes are:

~~~text
8tml-publish/1 LF OP LF ID LF CHALLENGE LF NAME LF SIZE LF CONTENT
~~~

List uses an empty NAME and canonical decimal size 0. Put signs source while streaming it once; no JSON envelope or page/post/draft metadata is sent. Reply lines are ASCII `key: value` with LF, bounded to 255 characters. Unknown fields are ignored. Required fields and HTTP framing are validated before success; errors, warnings and the reported public URL are surfaced.

Returned public URLs may contain `@` in the path, for example `/@keato/index.8tml`. Publisher rejects user credentials in the URL authority.

Remote paths have at most 64 characters. Every slash-separated segment starts with an ASCII letter or digit and may then contain letters, digits, hyphens, underscores and dots. Publisher lowercases the chosen path before checking collisions and showing confirmation. Local paths remain separate. [T8wn filename rules](https://t8wn.com/8tml/reference/publishing-api/file-names/)

Local sources may be `.8tml`, `.8ss` or `.txt`, case-insensitively. All three formats use the ASCII/LF codec. 8TML sources require an 8TML 1 header. 8SS and plain text are sent as literal source. The server controls accepted remote types and its advertised size cap. T8wn's status endpoint advertised 16,384 bytes on 3 December 2026. A host `.md` request returned HTTP 415 with `bad-type`. Save As `.txt` allows publication of literal text from other Editor suffixes. [T8wn reference endpoint status](http://t8wn.com/api/publish?op=status)

The put reply's size describes the stored file. T8wn adds `style: plot.8ss` to pages without a stylesheet and reports the change in a warning. Authenticated T8wn tests recorded exact `.8ss` and `.txt` public-source readback, and one SD C64U `.8tml` publication with that documented warning. See [todo](../todo.md) for current acceptance status. [T8wn publishing guide](https://t8wn.com/8tml/guides/publishing/)

## Replacement and failure

Publisher checks the advertised size cap and requests the existing-name list before asking to publish or replace. An observed existing name requires affirmative replacement confirmation. The draft has no conditional write operation: another writer can change the destination between list and put. The UI discloses this limitation.

The receive loop allows 45 seconds without progress and 180 seconds total per response. Each signed operation requests a new challenge. Uncertain writes are never retried automatically. A disconnect after transmission can mean the server committed the file; inspect the remote result before another attempt. Local source is never modified by publication.

Legacy CMS, WordPress, relay and custom JSON handlers remain in the repository pending replacement acceptance and caller tracing. They are not the independent Publisher's protocol. Prior release assets retain their original behavior.
