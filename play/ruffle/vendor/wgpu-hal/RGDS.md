# wgpu-hal 30.0.2, vendored for the RG DS

The crates.io release unchanged except `src/gles/command.rs`: a multisampled colour attachment with a resolve
texture renders straight into that texture through GL_EXT_multisampled_render_to_texture (the samples stay in the
GPU's tile buffer) even when the pass stores the attachment. Ruffle stores it between the passes of one picture and
nothing else reads it. `RGDS_FLASH_TILE_MSAA=0` turns the change off. The examples are not vendored.
