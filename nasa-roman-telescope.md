This viewer allows to view interactively and locally the latest massive images from Nasa's Roman Telescope

1) Download the largest TIFFs (print size - several gigabytes) from
    https://science.nasa.gov/asset/roman/orion-nebula/

2) Download and install VIPS from
    https://www.libvips.org/install.html

3) open a terminal or acommand-prompt in the folder where you downloaded the TIFF and type:
   ```
    vips --vips-progress tiffsave Full-Res-For-Print.tif orion_nebula.tif --Q 80 --compression jpeg --tile --pyramid --tile-width 512 --tile-height 512
    ```
4) Download, install or unzip portable-vliv from https://github.com/delhoume/portablevliv/releases

5) run it
    <img width="1312" height="940" alt="image" src="https://github.com/user-attachments/assets/8499452d-e7b3-4382-9ce7-f12c8abdb744" />

   <img width="1312" height="940" alt="image" src="https://github.com/user-attachments/assets/5dead527-211a-4337-8a0c-00ccb68b4f88" />

6) do the same for  https://science.nasa.gov/asset/roman/galactic-center/m and other images


<img width="909" height="372" alt="image" src="https://github.com/user-attachments/assets/71b0f4d7-86e7-4822-b985-228cc9d365ad" />

