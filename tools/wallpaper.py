"""Any picture into a Lock Screen picture of the image: wallpaper.py IN OUT.jpg [ACROSS [DOWN]] (assets/wallpapers). It
fills 375 x 320, the middle kept (or 0 the left or top to 1 the right or bottom), and is saved as a baseline JPEG with nothing in it but the picture: no camera, place, date or program."""
import sys
from PIL import Image, ImageOps

W, H = 375, 320


def fit(src, dst, across=.5, down=.5, quality=86):
    im = ImageOps.exif_transpose(Image.open(src)).convert('RGB')
    im = ImageOps.fit(im, (W, H), Image.LANCZOS, centering=(across, down))
    out = Image.new('RGB', (W, H))
    out.paste(im)
    out.save(dst, 'JPEG', quality=quality, optimize=True, progressive=False, subsampling='4:2:0')


if __name__ == '__main__':
    fit(sys.argv[1], sys.argv[2], *map(float, sys.argv[3:]))
