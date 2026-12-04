import unittest

from routes import Route


class RouteTest(unittest.TestCase):
    def test_itinerary(self):
        route = Route("coast", ["Harbour", "Lighthouse"])
        expected = "1. Harbour\n2. Lighthouse"
        self.assertEqual(route.itinerary(), expected)

    def test_return_trip(self):
        outbound = Route("coast", ["Harbour", "Lighthouse"])
        inbound = outbound.reverse()
        self.assertEqual(inbound.stops, ["Lighthouse", "Harbour"])


if __name__ == "__main__":
    unittest.main()
