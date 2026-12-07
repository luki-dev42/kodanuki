SCENE  := scenes/keyboard.sdf
CONFIG := target/configs/render_fast.toml

render viewer export test view-test clean:
	@ target/workflow.py $@ $(SCENE) $(CONFIG)
