"""code.py code.gray OUT.png: what the pretend screen shows, turned upright and shrunk to the preview's size on the MPC."""
import sys
from PIL import Image
Image.frombytes('L', (800, 1280), open(sys.argv[1], 'rb').read()).transpose(Image.Transpose.ROTATE_90).resize((384, 240), Image.Resampling.BILINEAR).save(sys.argv[2])
