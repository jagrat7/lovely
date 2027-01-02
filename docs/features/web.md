# Web wallpapers

Wallpapers made as web pages run in a browser of their own, in separate programs. They start
with the first page and end when none is left, so the others never pay for them.

## Sub-features

| What | Automatic test |
|---|---|
| A page is drawn, and comes on once it has painted | `frames.integration.test.ts`, `web.integration.test.ts` |
| Pages without a workshop id, from outside the library, or beside another page | `web.integration.test.ts` |
| The browser ends after the last page | none |
| A crash of the browser leaves the engine running, and the page comes back | `web.integration.test.ts` |
| Pages don't need an X server | `web.integration.test.ts`, without WebGL, which needs a graphics card |

## How to get to it

- `show` with the `id` of a web wallpaper.

## Driving it with tools/verify.ts

`web` is a blue page with a small white dot that moves along the top.

```
tools/verify.ts start 640x360
tools/verify.ts show web | jq -c '.[] | {id}'; sleep 5
tools/verify.ts shot web
tools/verify.ts status | jq -c .memory_mb
tools/verify.ts show gif | jq -c '.[] | {id}'; sleep 1; tools/verify.ts shot gif
for i in $(seq 30); do
  tools/verify.ts status | jq -e '.memory_mb | has("lwe-web-service") | not' >/dev/null && break; sleep 1
done
tools/verify.ts status | jq -c .memory_mb
tools/verify.ts stop
```

- `web` is blue with the dot, and `gif` is red or yellow.
- `lwe-web-service` and `lwe-web-helper` are in the first `memory_mb`, and gone from the last.
  The browser leaves some seconds after the page, so the check waits up to 30.

## Gotchas

- Errors about Vulkan, EGL and GPU in the log are normal here.
