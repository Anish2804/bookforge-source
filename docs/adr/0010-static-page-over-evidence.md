# 10. The page is static and reads evidence files, not the service

Status: accepted

## Decision

1. The page works from any static host. Native results are files built from `evidence/`, and interaction runs in the browser build. The service only adds jobs and streams.
2. A build step turns evidence into page data and copies the source of each record along. A number cannot be typed into the page, and it cannot appear without its commit and command.
3. The page learns from `service.json` whether a service stands behind it. A static copy therefore never asks for an API that is not there.
4. The service serves the page itself. One origin means no cross-origin permission, and the session cookie stays `HttpOnly` and `SameSite=Strict`.
5. Charts are written for this page: few forms, exact control over labels, keyboard and tables. A chart library would have cost more than the whole script budget used now.
6. React manages the screens. Drawings that change with each frame are canvas and bypass it.

## Consequences

- New evidence reaches the page only through a build. An old page keeps showing old numbers, with their old commit.
- The page cannot show a result for which no evidence file exists. It says that it is unavailable.
- Chart code is ours to maintain, including its accessibility.

## Rejected

- **Reading results from the service.** The published copy would need a second data path, and the two could disagree.
- **Server rendering.** The page has no per-request content, and the first view already meets its paint target.
- **WebGL for the drawings.** The canvas holds 60 frames per second, and a second drawing path would need its own fallback.
