.SILENT:
.PHONY: render clean

SCENE  := scenes/gallery.sdf
CONFIG := target/configs/render_final.toml

render clean:
	target/workflow.py $@ $(SCENE) $(CONFIG)
