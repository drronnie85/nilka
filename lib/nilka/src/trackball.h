#pragma once
// Трекбол (T-Deck): кроки -> стрілки, клік -> Enter, утримання -> Menu — подіями nilka::kbd, тож їх однаково розуміють
// поля вводу, термінал і (як кнопки) усе інше.
namespace nilka {
namespace trackball {

void begin();
void poll(); // таск вводу

} // namespace trackball
} // namespace nilka
