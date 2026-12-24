#ifndef TEXT_ORDER_H
#define TEXT_ORDER_H

// Alphabetical order for names and paths: case-insensitive, with numbers in
// the natural order ("Track 2" < "Track 10"). 0 if there is no difference.
int compareText(const char* a, const char* b);

#endif  // TEXT_ORDER_H
