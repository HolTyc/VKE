"""Draws every picture of the game. Run: python3 art/make_art.py   (needs only Pillow)"""
import pathlib
import children
import interface
import village

OUT = pathlib.Path(__file__).resolve().parent.parent / 'assets'
if __name__ == '__main__':
    interface.make(OUT)
    village.make(OUT)
    children.make(OUT)
