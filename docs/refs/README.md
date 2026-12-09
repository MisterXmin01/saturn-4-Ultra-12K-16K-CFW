# docs/refs – third-party reference material

Collected 2026-12-09 from the repos the owner named. Rule: copy only what the licence allows and no Elegoo files
(CLAUDE.md rule 6); everything else is summarised in our own words with a link.

| File | What | Source / licence |
|---|---|---|
| [`sdcp_v3.txt`](sdcp_v3.txt) | Condensed SDCP V3 protocol (discovery, websocket topics, all commands, enums, upload API, print-end causes) with the S4U's real behaviour per command | [cbd-tech/SDCP…V3.0.0](https://github.com/cbd-tech/SDCP-Smart-Device-Control-Protocol-V3.0.0) @f9772157 (no licence file: summarised) |
| [`sdcp_s4u_alfiedennen/`](sdcp_s4u_alfiedennen/) | Real-device SDCP notes on a 16K V1.5.6 (silent commands, BUSY after upload, preheat hold, RTSP session leak) | [alfiedennen/sdcp-saturn-4-ultra](https://github.com/alfiedennen/sdcp-saturn-4-ultra) @d2535192, MIT, copied verbatim |
| [`goo_format.txt`](goo_format.txt) | `.goo` V3.0 layout (header offsets, layer table, image RLE + checksum); reader: [`tools/goo_info.py`](../../tools/goo_info.py) | facts from [sn4k3/UVtools](https://github.com/sn4k3/UVtools) `GooFile.cs` (AGPL: not copied) |
| [`upstream_tritorio/`](upstream_tritorio/) | Upstream state, board reports from issues #1 (12K V1.5.3) and #3 (16K V1.5.6B), open PR #2 (jog / home / resin level / light / Stock Mode) with its RE note and `sgjog.c` | [Tritorio/saturn4-fw](https://github.com/Tritorio/saturn4-fw), GPL-3.0 like this repo |
| [`elegoo_usb_stick_taiwantech.txt`](elegoo_usb_stick_taiwantech.txt) | What the stock USB stick holds (12K manual spec page, a Saturn 3 Ultra `.goo` sample); no firmware there | [TaiwanTechDigitalAtelier/Elegoo-Saturn4-Ultra](https://github.com/TaiwanTechDigitalAtelier/Elegoo-Saturn4-Ultra) (Elegoo files: not copied) |

Not downloaded on purpose: the Google Drive firmware links in upstream issue #1 (untrusted copies of Elegoo images; get stock
images with `tools/fetch_stock.py` from a printer or `tools/get_firmware_url.sh` from Elegoo and check them against `tools/targets.py`).

Worth reading online (not copied): [danielcherubini/elegoo-homeassistant](https://github.com/danielcherubini/elegoo-homeassistant)
(broadest SDCP client), [WalkerFrederick/sdcp-centauri-carbon](https://github.com/WalkerFrederick/sdcp-centauri-carbon) (FDM sibling
captures), [gatecat/prjoxide](https://github.com/gatecat/prjoxide) (Lattice Nexus bitstream documentation, for `ChituFPGA.bin`).
