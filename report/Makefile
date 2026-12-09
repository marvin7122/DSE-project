# Build the report with latexmk (lualatex + biber). Output: build/main.pdf
.PHONY: all watch clean

all:
	latexmk main.tex

watch:
	latexmk -pvc main.tex

clean:
	latexmk -C main.tex
	rm -rf build
