# Makefile - HW1 IT4062/IT4062E
# Tuong thich gcc (Ubuntu) va clang (macOS)

CC      ?= gcc
CFLAGS  = -Wall -Wextra -std=c11 -pedantic -g
TARGET  = user_manager
SRCS    = main.c user_manager.c
OBJS    = $(SRCS:.c=.o)
HEADERS = user_manager.h

# Dat ten co dinh de khong bi bien moi truong NAME ghi de.
STUDENT_NAME = NguyenThanhBach
STUDENT_ID   = 20235660
ZIP_NAME     = $(STUDENT_NAME)_$(STUDENT_ID)_HW1.zip

.PHONY: all clean run zip help

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

%.o: %.c $(HEADERS)
	$(CC) $(CFLAGS) -c $< -o $@

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(OBJS) $(TARGET) $(ZIP_NAME)
	@echo "==> Cleaned."

zip: clean
	@files="$(SRCS) $(HEADERS) Makefile user.txt"; \
	if command -v zip >/dev/null 2>&1; then \
		zip -r $(ZIP_NAME) $$files; \
	else \
		python3 -c "import zipfile; files='$$files'.split(); z=zipfile.ZipFile('$(ZIP_NAME)','w',zipfile.ZIP_DEFLATED); \
[z.write(f) for f in files]; z.close()"; \
	fi
	@echo "==> Created $(ZIP_NAME)"

help:
	@echo "make        - compile"
	@echo "make run    - run ./$(TARGET)"
	@echo "make zip    - pack $(ZIP_NAME)"
	@echo "make clean  - remove binaries"
