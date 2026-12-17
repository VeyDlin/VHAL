# Host checks of the zephyr folder: the workspace installer and the image check, both in Python. They need Python 3.10 or newer and no
# network. PythonTests.cmake runs the unit tests of every test_*.py file here.

vhal_check(PythonTests.cmake)

vhal_declared(test_*.py test_install.py test_check_image.py)
