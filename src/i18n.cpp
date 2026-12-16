// SPDX-License-Identifier: GPL-3.0-or-later
#include "i18n.hpp"

#include <cctype>
#include <cstdlib>
#include <map>
#include <string_view>

namespace undershell {

namespace {
std::string g_lang = "system";

bool localeSpanish(std::initializer_list<const char*> vars) {
  for (const char* v : vars) {
    const char* s = std::getenv(v);
    if (s && *s) return std::string_view(s).starts_with("es");
  }
  return false;
}
}  // namespace

void setUiLanguage(const std::string& lang) { g_lang = lang == "en" || lang == "es" ? lang : "system"; }
const std::string& uiLanguage() { return g_lang; }

bool spanishUi() {
  if (g_lang != "system") return g_lang == "es";
  return localeSpanish({"LC_ALL", "LC_MESSAGES", "LANG"});
}

bool spanishDates() {
  if (g_lang != "system") return g_lang == "es";
  return localeSpanish({"LC_ALL", "LC_TIME", "LANG"});
}

std::string optionLabel(const std::string& value, bool es) {
  if (value == "splatter") return es ? "Salpicadura de pintura" : "Paint splatter";
  if (value == "splatter_ink") return es ? "Mancha de tinta" : "Ink blot";
  if (value == "splatter_spray") return es ? "Rocío de pintura" : "Paint spray";
  if (value == "splatter_drip") return es ? "Pintura que escurre" : "Dripping paint";
  if (value == "splatter_brush") return es ? "Pincel seco" : "Dry brush";
  if (value == "wallpaper_clone") return es ? "Clonar fondo" : "Clone wallpaper";
  if (value == "loop") return es ? "Ciclo" : "Loop";
  if (value == "aquarium") return es ? "Pecera" : "Aquarium";
  if (value == "terrarium") return es ? "Terrario" : "Terrarium";
  if (value == "rainy_room") return es ? "Cuarto bajo la lluvia" : "Rainy room";
  if (value == "scope") return es ? "Osciloscopio" : "Oscilloscope";
  if (value == "meters") return es ? "Medidores estéreo" : "Stereo level meters";
  if (value == "spectrogram") return es ? "Espectrograma" : "Spectrogram";
  static const std::map<std::string_view, const char*> kEs = {
      {"album", "Álbum"}, {"analog", "Analógico"}, {"auto", "Auto"}, {"badge", "Insignia"}, {"banner", "Banner"},
      {"bar", "Barra"}, {"bars", "Barras"}, {"bighour", "Hora grande"}, {"bonfire", "Hoguera"}, {"brand", "Marca"},
      {"burst", "Estallido"}, {"center", "Centro"}, {"circle", "Círculo"}, {"clover4Leaf", "Trébol de 4"},
      {"clover8Leaf", "Trébol de 8"}, {"column", "Columna"}, {"cookie12Sided", "Galleta 12"}, {"cookie4Sided", "Galleta 4"},
      {"cookie6Sided", "Galleta 6"}, {"cookie7Sided", "Galleta 7"}, {"cookie9Sided", "Galleta 9"}, {"cover", "Portada"}, {"graph", "Gráfica"}, {"grid", "Cuadrícula"}, {"weeks", "Semanas"},
      {"curtain", "Cortina"}, {"custom", "Personalizado"}, {"cycle", "Ciclo"}, {"dash", "Guion"}, {"demo", "Demo"},
      {"digital", "Digital"}, {"dot", "Punto"}, {"dots", "Puntos"}, {"down", "Abajo"}, {"en", "Inglés"}, {"es", "Español"},
      {"fire", "Fuego"}, {"flip", "Flip"}, {"flower", "Flor"}, {"font", "Fuente"}, {"frame", "Marco"}, {"glass", "Vidrio"},
      {"goodnight", "Buenas noches"}, {"gradient", "Degradado"}, {"grand", "Grande"}, {"halo", "Halo"}, {"hide", "Ocultar"},
      {"inline", "En línea"}, {"inside", "Dentro"}, {"inside_out", "Desde dentro"}, {"inward", "Hacia dentro"},
      {"left", "Izquierda"}, {"line", "Línea"}, {"long", "Larga"}, {"metal", "Metal"}, {"minimal", "Mínimo"},
      {"mono", "Mono"}, {"none", "Ninguno"}, {"numeric", "Numérica"}, {"orb", "Orbe"}, {"outline", "Contorno"},
      {"outward", "Hacia fuera"}, {"oval", "Óvalo"}, {"pentagon", "Pentágono"}, {"pill", "Píldora"}, {"plain", "Simple"},
      {"poster", "Póster"}, {"primary", "Primario"}, {"puffyDiamond", "Diamante"}, {"radial", "Radial"}, {"ribbon", "Cinta"},
      {"right", "Derecha"}, {"rings", "Anillos"}, {"rounded", "Redondeado"}, {"secondary", "Secundario"},
      {"segments", "Segmentos"}, {"short", "Corta"}, {"show", "Mostrar"}, {"slash", "Barra /"}, {"softBurst", "Estallido suave"},
      {"space", "Espacio"}, {"spiral", "Espiral"}, {"split", "Dividido"}, {"square", "Cuadrado"}, {"stacked", "Apilado"},
      {"strokes", "Trazos"}, {"sunny", "Sol"}, {"system", "Sistema"}, {"tertiary", "Terciario"}, {"theme", "Tema"},
      {"up", "Arriba"}, {"verySunny", "Sol intenso"}, {"vortex", "Vórtice"}, {"wall", "Muro"}, {"wave", "Onda"},
      {"spotify", "Spotify"}, {"on_surface", "Texto"}, {"tilt", "Inclinar"}, {"muzzle", "Fogonazo"}, {"manga", "Manga"}, {"flash", "Realista"}, {"pin", "Esquinas"}, {"mesh", "Malla"},
      {"flat", "Plana"}, {"arc", "Arco"}, {"bulge", "Abombar"}, {"flag", "Bandera"}, {"cylinder", "Cilindro"},
      {"smooth", "Suave"}, {"text", "Solo texto"}, {"electric", "Electricidad"}, {"bolts", "Rayos"}, {"plasma", "Plasma"}, {"blue", "Azul eléctrico"}, {"sfx", "Onomatopeyas"}, {"mix", "Mezcla"},
      {"english", "Inglés"}, {"japanese", "Japonés"}, {"korean", "Coreano"}, {"chinese", "Chino"}, {"comic", "Cómic"},
      {"classic", "Clásicos"}, {"speedlines", "Líneas manga"}, {"focus", "Enfoque"},
      {"parallel", "Velocidad"}, {"rain", "Lluvia"}, {"ripples", "Ondas en el agua"}, {"water", "Agua"}, {"neon", "Neón"}, {"fireworks", "Fuegos artificiales"}, {"terminal", "Terminal"}, {"tv", "Televisión"}, {"static", "Estática"}, {"colorbars", "Carta de ajuste"},
      {"nosignal", "Sin señal"}, {"media", "Tus videos"}, {"channels", "Canales"}, {"fill", "Llenar"}, {"fit", "Encajar"}, {"clip", "Recortar"}, {"marquee", "Cinta"}, {"code", "Código"},
      {"spectrum", "Espectro"}, {"matrix", "Matrix"}, {"monitor", "Monitor del sistema"}, {"green", "Verde"}, {"amber", "Ámbar"}, {"peony", "Peonía"}, {"willow", "Sauce"}, {"heart", "Corazón"}, {"star", "Estrella"},
      {"bolt", "Rayo"}, {"note", "Nota"}, {"arrow", "Flecha"}, {"snow", "Nieve"}, {"petals", "Pétalos"}, {"black", "Negro"}, {"white", "Blanco"}, {"top", "Arriba"}, {"bottom", "Abajo"}, {"straight", "Recto"}, {"3", "3 × 3"}, {"4", "4 × 4"}, {"5", "5 × 5"},
      {"diamond", "Rombo"}, {"trapezoid", "Trapecio"}, {"parallelogram", "Paralelogramo"}, {"chevron", "Chevrón"},
      {"cross", "Cruz"}, {"crescent", "Luna creciente"}, {"drop", "Gota"}, {"cloud", "Nube"}, {"ticket", "Boleto"},
      {"shield", "Escudo"}, {"arch", "Arco"}, {"rect", "Rectángulo"}, {"ellipse", "Elipse"}, {"triangle", "Triángulo"}, {"polygon", "Polígono"}, {"ring", "Anillo"},
      {"solid", "Sólido"}, {"pulse", "Pulso"}, {"glow", "Brillo"}, {"stretch", "Estirar"}, {"bounce", "Rebote"},
      {"retro", "Retro"}, {"sticker", "Sticker"}, {"chrome", "Cromo"}, {"glitch", "Glitch"}, {"rainbow", "Arcoíris"},
      {"typewriter", "Máquina de escribir"}, {"flicker", "Parpadeo"}, {"shake", "Temblor"}, {"letters", "Letras que saltan"},
      {"now", "Ahora"}, {"card", "Tarjeta"}, {"hours", "Horas"}, {"metric", "Métrico (°C)"}, {"imperial", "Imperial (°F)"}, {"color", "Color"},
      {"paper", "Papel"}, {"write", "Escribir"}, {"open", "Abrir"},
      {"warm", "Cálido"}, {"cool", "Frío"}, {"noir", "Noir"}, {"vintage", "Vintage"}, {"dream", "Sueño"}, {"night", "Noche"},
      {"vivid", "Vívido"}, {"faded", "Desvaído"}, {"duotone", "Duotono"},
      {"pond", "Onda de agua"}, {"aura", "Aura"}, {"stars", "Estrellas"}, {"pixels", "Píxeles"}, {"life", "Vida"}, {"lava", "Lámpara de lava"}, {"globe", "Globo"}, {"lasers", "Láseres"}, {"fan", "Abanico"}, {"stage", "Escenario"}, {"concert", "Concierto"}, {"cassette", "Casete"}, {"ocean", "Océano"}, {"rise", "Ascendente"},
      {"arcane", "Arcana"}, {"holy", "Sagrada"}, {"frost", "Escarcha"}, {"nature", "Naturaleza"}, {"infernal", "Infernal"}, {"void", "Vacío"},
      {"field", "Cielo"}, {"warp", "Velocidad luz"}, {"constellation", "Constelaciones"}, {"gold", "Oro"},
      {"agenda", "Agenda"}, {"month", "Mes"}, {"week", "Semana"}, {"day", "Día"}, {"monday", "Lunes"}, {"sunday", "Domingo"},
      {"lines", "Tres líneas"}, {"karaoke", "Karaoke"}, {"slide", "Deslizar"}, {"fade", "Fundido"}, {"pop", "Salto"}, {"title", "Título"},
      {"always", "Siempre"}, {"playing", "Mientras suena"}, {"missing", "Si falta"},
      {"sheet", "Hoja"}, {"vinyl", "Vinilo"}, {"tile", "Mosaico"}, {"strip", "Tira"},
      {"portrait", "Vertical"}, {"cyber", "Cyber"}, {"upper", "MAYÚSCULAS"}, {"normal", "Normal"},
      {"ink", "Tinta"}, {"accent", "Acento"},
      {"medieval", "Medieval"}, {"islamic", "Medio Oriente"}, {"egyptian", "Egipcio"}, {"greek", "Griego"}, {"roman", "Romano"}, {"orbit", "Órbita"}, {"gauges", "Tacómetros"}, {"bubbles", "Burbujas"},
      {"balanced", "Equilibrado"}, {"ornate", "Ornamentado"}, {"corners", "Esquinas"}, {"top_bottom", "Arriba y abajo"},
      {"colon", "Dos puntos"}, {"surface", "Superficie"},
  };
  static const std::map<std::string_view, const char*> kEn = {
      {"bighour", "Big hour"}, {"goodnight", "Good night"}, {"en", "English"}, {"es", "Spanish"},
      {"islamic", "Middle Eastern"}, {"top_bottom", "Top & bottom"},
      {"clover4Leaf", "Clover 4"}, {"clover8Leaf", "Clover 8"}, {"cookie12Sided", "Cookie 12"}, {"cookie4Sided", "Cookie 4"},
      {"cookie6Sided", "Cookie 6"}, {"cookie7Sided", "Cookie 7"}, {"cookie9Sided", "Cookie 9"}, {"slash", "Slash /"},
      {"on_surface", "Text"}, {"pin", "Corners"}, {"muzzle", "Muzzle flash"}, {"electric", "Electricity"}, {"sfx", "Onomatopoeia"}, {"speedlines", "Speed lines"}, {"petals", "Sakura petals"}, {"ripples", "Ripples"}, {"neon", "Neon sign"}, {"fireworks", "Fireworks"}, {"monitor", "System monitor"}, {"tv", "TV"}, {"static", "Static"}, {"colorbars", "Colour bars"},
      {"nosignal", "No signal"}, {"media", "Your videos"}, {"comic", "Comic"}, {"blue", "Electric blue"}, {"flash", "Realistic"}, {"3", "3 × 3"}, {"4", "4 × 4"}, {"5", "5 × 5"},
      {"letters", "Jumping letters"}, {"pond", "Water wave"}, {"warp", "Light speed"}, {"field", "Sky"}, {"lines", "Three lines"}, {"metric", "Metric (°C)"}, {"imperial", "Imperial (°F)"},
  };
  const auto& table = es ? kEs : kEn;
  if (auto it = table.find(value); it != table.end()) return it->second;
  // camelCase / snake_case -> "Words like this"
  std::string out;
  for (size_t i = 0; i < value.size(); ++i) {
    const char c = value[i];
    if (c == '_' || c == '-') {
      out += ' ';
    } else if (i > 0 && std::isupper(static_cast<unsigned char>(c))) {
      out += ' ';
      out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    } else {
      out += c;
    }
  }
  if (!out.empty()) out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
  return out;
}

}  // namespace undershell
