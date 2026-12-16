.. _eval_adxl357_ardz:

EVAL-ADXL357-ARDZ
#################

Overview
********

The EVAL-ADXL357-ARDZ is a 3-axis digital accelerometer Arduino shield powered
by the Analog Devices ADXL357.

.. figure:: eval_adxl357_ardz.webp
   :align: center
   :alt: EVAL-ADXL357-ARDZ

Programming
***********

Set ``--shield eval_adxl357_ardz`` when you invoke ``west build``. For example:

.. zephyr-app-commands::
   :zephyr-app: samples/sensor/sensor_shell
   :board: rpi_pico
   :shield: eval_adxl357_ardz
   :goals: build

Requirements
************

This shield can only be used with a board which provides a configuration for
Arduino connectors and defines node aliases for SPI and GPIO interfaces (see
:ref:`shields` for more details).

References
**********

- `EVAL-ADXL357-ARDZ product page`_
- `EVAL-ADXL357-ARDZ user guide`_
- `EVAL-ADXL357-ARDZ schematic`_
- `ADXL357 product page`_
- `ADXL357 data sheet`_

.. _EVAL-ADXL357-ARDZ product page:
   https://www.analog.com/en/resources/evaluation-hardware-and-software/evaluation-boards-kits/eval-adxl357-ardz.html

.. _EVAL-ADXL357-ARDZ user guide:
   https://wiki.analog.com/resources/eval/user-guides/eval-adicup3029/hardware/adxl357

.. _EVAL-ADXL357-ARDZ schematic:
   https://www.analog.com/media/en/evaluation-documentation/evaluation-design-files/eval-adxl357-ardz-designsupport.zip

.. _ADXL357 product page:
   https://www.analog.com/en/products/adxl357.html

.. _ADXL357 data sheet:
   https://www.analog.com/media/en/technical-documentation/data-sheets/adxl357.pdf
