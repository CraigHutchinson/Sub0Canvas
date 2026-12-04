"""Read route stops and produce a compact itinerary."""

from pathlib import Path


class Route:
    def __init__(self, name: str, stops: list[str]):
        self.name = name
        self.stops = stops

    def itinerary(self) -> str:
        numbered = []
        for index, stop in enumerate(self.stops, start=1):
            numbered.append(f"{index}. {stop}")
        return "\n".join(numbered)

    def reverse(self) -> "Route":
        stops = list(reversed(self.stops))
        name = f"{self.name} (return)"
        return Route(name, stops)


def read_route(path: Path) -> Route:
    lines = path.read_text(encoding="utf-8").splitlines()
    stops = [line.strip() for line in lines if line.strip()]
    return Route(path.stem, stops)
