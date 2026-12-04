# Route sample

The Python program formats an itinerary and reverses the order of stops
for the return trip.

## Run the tests

From this directory, run `PYTHONPATH=src python3 -m unittest discover -s tests`.
You can also configure this directory as a CMake project and run CTest.

## Source layout

- `src/routes.py` defines the route and reads a list of stops.
- `tests/test_routes.py` verifies the itinerary and return trip.
- `cmake/Routes.cmake` registers the Python test with CTest.
