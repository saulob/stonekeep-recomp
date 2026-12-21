"""Source files the contract tests read. A failed assertIn or assertRegex names the file and its size instead of printing it,
and a slice (a function body cut out of a file) names the lines it came from."""


class SourceText(str):
    def __new__(cls, text, name="source", first_line=1):
        self = super().__new__(cls, text)
        self.name = name
        self.first_line = first_line
        return self

    def __repr__(self):
        lines = max(1, self.count("\n") + (0 if self.endswith("\n") else 1))
        return "<%s, lines %d-%d, %d characters>" % (self.name, self.first_line, self.first_line + lines - 1, len(self))

    def __getitem__(self, key):
        part = super().__getitem__(key)
        if not isinstance(key, slice):
            return part
        start = key.indices(len(self))[0]
        return SourceText(part, self.name, self.first_line + self.count("\n", 0, start))
