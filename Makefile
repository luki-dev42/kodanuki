SCENE  := scenes/keyboard.sdf
CONFIG := target/configs/render_final.toml

render viewer terminal export test view-test clean:
	@ target/workflow.py $@ $(SCENE) $(CONFIG)
