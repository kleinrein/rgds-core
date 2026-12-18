CORE OS 0.9.4.2 updates Tanuki3DS on the RG DS and RG DS Plus. The new renderer is enabled automatically for games using the bundled 3DS engine.

## 3DS graphics

- Tanuki hands finished screen textures directly to the display thread, avoiding two copies per frame.
- For supported effects, it reads stencil values directly and reuses colour textures. It also skips graphics operations that would leave the picture unchanged.
- On the Plus, compatible screen layouts can use the display hardware to resize the picture. Sharp fill keeps its original filter.

In a short Pokémon Ultra Sun outdoor test at 2× on the Plus, the renderer presented 29.72 screen pairs per second with the optimizations enabled and 27.11 with them disabled. Each run covered about 25 seconds. Counts include repeated frames.

Try 2× resolution first. Lower it if a demanding game slows down. Performance varies by game and scene, and 3× can still be demanding.

## Battery reporting

The startup battery check now ignores failed and out-of-range voltage readings. When unplugged, it only lowers the gauge if it exceeds the voltage-based estimate by more than ten percentage points after allowing for voltage sag.

## Save compatibility

We tested Mario Kart 7 resume points in both directions between 0.9.4.1 and 0.9.4.2 on both handhelds, and Super Mario 3D Land on the RG DS. Keep an in-game save before updating. Pocket Native uses a separate engine and save folder.

## Update or install

On Wi-Fi, press **Y** on the Home update banner or open **Settings → Updates**. If you installed a custom Tanuki3DS engine on your data partition, it still takes priority over the bundled version.

For a fresh install, download **RG DS Flasher** from Assets and use a spare microSD card of at least 8 GB. On the Plus, use the first card slot.
