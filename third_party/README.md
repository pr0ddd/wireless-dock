# Source provenance

This tree contains the source subsets used by Wireless Dock. Local changes are
visible in the checkout. The links identify the bases of the forks, not a
claim that the code here is identical to those trees.

| Component | Upstream revision | Scope | Terms |
| --- | --- | --- | --- |
| Sunshine | [2ad5224a](https://github.com/LizardByte/Sunshine/tree/2ad5224a79f5c89a9ca064d0c4a75efe81474338) | Crypto helpers and Wireless Dock host, pairing and per-display session logic | [GPLv3](sunshine/LICENSE), [notice](sunshine/NOTICE) |
| Moonlight Qt | [55b2e2e8](https://github.com/moonlight-stream/moonlight-qt/tree/55b2e2e8f5c73b51aef77300d597e205bddaceda) | Dock receiver, independent decoders, presenters and sample frames | [GPLv3](moonlight-qt/LICENSE) |
| Moonlight Common C | [ab8181ca](https://github.com/moonlight-stream/moonlight-common-c/tree/ab8181cabaea5deb69d4c7d3911a04ecdfa4e114) | Protocol sources, Dock framing and build rules | [GPLv3 with upstream exception](moonlight-common-c/LICENSE.txt) |
| ENet | [dc2b340a](https://github.com/cgutman/enet/tree/dc2b340ad5014bdda041b331a118410569475e04) | Transport dependency | [MIT](moonlight-common-c/enet/LICENSE) |
| nanors | [5c1685d9](https://github.com/sleepybishop/nanors/tree/5c1685d972b1b8c9d1d11891d13b446b38d37415) | Reed–Solomon dependency | [MIT](moonlight-common-c/nanors/LICENSE) |

Wireless Dock contributions in the first three trees include changes for
0.1.0, December 2026. Existing third-party copyrights and license terms apply.
See the [runtime notices](../licenses/NOTICE.txt) and the
[release checklist](../docs/RELEASING.md) for packaged dependencies.
