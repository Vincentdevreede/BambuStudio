#pragma once
// The words by which asks_for() recognises an order in the languages other than Dutch and English.
//
// Every line is "key: words". A word is the start of a word in the sentence, so "dreh" also covers "drehen";
// "_" is a space, and at the end it closes the word. "^" only matches at the start of the sentence, "$" at the end,
// and "~" matches anywhere, also inside a word.
// "unless" has words that show that the sentence is in another language, in which a word under "not" means something else,
// such as the Portuguese "no" for "in the". Languages
// that do not separate words with spaces match anywhere. For an action "verbs / subjects": a verb is enough by
// itself, a subject counts together with a general verb.
//   general   verbs that say nothing about what is changed      asking   makes the sentence a question or a remark
//   remove    verbs for taking something away                   asks     the same, unless the sentence is polite
//   polite    makes a sentence with "?" an order after all
//   not       says that something must not happen            none     the same, but "no support" can be a setting
//   keep      removing one of these is not removing an object   infill, wall, support, layer, brim, speed   settings
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace Slic3r { namespace GUI {

struct AssistantWords
{
    using List = std::vector<std::string>;
    struct Entry { List words, about; };

    std::string                  language;
    bool                         spaced = true;
    std::map<std::string, Entry> entries;

    // The sentence has a space around every word.
    bool has(const std::string &sentence, const std::string &word) const
    {
        if (word[0] == '~') return sentence.find(word.substr(1)) != std::string::npos;
        if (word[0] == '^') return sentence.compare(0, word.size(), " " + word.substr(1)) == 0;
        if (word.back() == '$') return sentence.size() >= word.size() && sentence.compare(sentence.size() - word.size(), word.size(), word.substr(0, word.size() - 1) + " ") == 0;
        if (!spaced && word.back() == ' ') return sentence.find(word.substr(0, word.size() - 1)) != std::string::npos;
        return sentence.find(spaced ? " " + word : word) != std::string::npos;
    }
    bool any(const std::string &sentence, const List &list) const
    {
        return std::any_of(list.begin(), list.end(), [&](const std::string &word) { return has(sentence, word); });
    }

    // The sentence without these phrases, which contain another word of the lists but do not mean it.
    static std::string without(std::string sentence, const List &phrases)
    {
        for (const auto &phrase : phrases)
            for (size_t at = 0; (at = sentence.find(phrase, at)) != std::string::npos;) sentence.replace(at, phrase.size(), " ");
        return sentence;
    }

    const Entry &operator[](const std::string &key) const
    {
        static const Entry none;
        const auto         it = entries.find(key);
        return it == entries.end() ? none : it->second;
    }

    AssistantWords(const char *name, bool with_spaces, const std::string &text) : language(name), spaced(with_spaces)
    {
        std::string key, word;
        bool        about = false;
        for (char c : text + "\n") {
            if (c == ':') { key = word; word.clear(); about = false; continue; }
            if (c != ' ' && c != '\n' && c != '/') { word += c == '_' ? ' ' : c; continue; }
            if (!word.empty()) (about ? entries[key].about : entries[key].words).push_back(word);
            word.clear();
            if (c == '/') about = true;
        }
    }
};

// Names that are the same everywhere, and Dutch and English remarks that other languages could take for an order.
inline const AssistantWords &assistant_names() // own: words that make a sentence Dutch or English
{
    static const AssistantWords names("", true, R"(not: niet_ nooit_ not_ never_ ^dont_ please_dont_ but_dont_ and_dont_ you_dont_ don_t_ doesn_t_ didn_t_ won_t_ can_t_ cannot_ shouldn_t_ wouldn_t_ couldn_t_ mustn_t_ niets_ nothing_ nicht_ inte_ jangan_ não_ не_ μη_ μην_ đừng_
none: geen_ no_ none_
aside: не_мог_бы не_могли_бы не_могла_бы не_міг_би не_могли_б не_могли_би не_могла_б อย่าง 不要了
own: geen_ het_ een_ dit_ deze_ maak_ zet_ graag_ naar_ the_ this_ that_ these_ those_ make_ please_ your_ its_ them_ parts_ of_ and_ with_ bigger_ smaller_
keep: pause support brim skirt raft
mm: mm_ millimet
cut: / onderaan onderkant onderste bovenaan bovenkant bovenste bottom_ top_ across
side: links rechts linker rechter linke rechte voorkant achterkant zijkant voorste achterste left right front back_ side_
asking: already staan_al zitten_al zit_al yesterday last_time got_rid i_removed i_deleted gisteren vorige_keer al_verwijderd
filament: / pla petg abs asa tpu filament
profile: / pla petg abs asa tpu pva silk matte basic standard preset profil strength fine_
bed: / pei plate cool_plate engineering textured supertack
plate: / plate
infill: infill
support: support
layer: layer
brim: brim)");
    return names;
}

inline const std::vector<AssistantWords> &assistant_words()
{
    static const std::vector<AssistantWords> words = {
{"de", true, R"(general: setz stell änder mach verwend benutz nimm nehm nutz wähl erhöh verringer reduzier senk vergrößer verkleiner aktivier deaktivier schalt füg gib_ geb wechs tausch leg_ lege öffne geh_ gehe pack bring einstell umstell pass_ passe anpass heb_ ersetz erstell platzier auswähl zuweis zuordn einbau hinzufüg einfüg ausmach anmach drucke_ druck_ drucken_ weitergedruckt soll_ möcht will_ hätte_gern brauche_ runter hoch_auf lad_ lade_
remove: entfern lösch weg_ wegmach wegnehm raus_ rausnehm rauswerf schmeiß von_der_platte_nehm von_der_platte_weg
not: nicht_ nie_ niemals_
none: kein
keep: paus filamentwechsel farbwechsel stütz support brim skirt raft einstellung druckplatte_
asking: wie_ was_ welche warum wieso weshalb wann_ wo_ wer_ wieviel wofür soll_ich sollte_ich sollten_wir sollen_wir lohnt kann_ich können_wir ob_ ^ist ^sind ^hat ^brauch muss_ich ^gibt womit habe_ich ich_habe hab_ich ich_hab bereits gestern letztes_mal beim_letzten weiß_nicht vielleicht vergessen wo_entsteh überhaupt hält_das
polite: kannst_du könntest_du können_sie könnten_sie würdest_du würden_sie kannst_
colours: rot_ rote blau grün gelb schwarz weiß grau orange lila violett rosa braun farb
compare: vergleich schneller unterschied sparsam spar wieviel weniger zeit
filament: färb / filament farb
profile: / profil voreinstellung material filamentprofil prozessprofil
bed: / druckplatte platte_ plattentyp bauplatte
plate: / platte druckplatte bauplatte druckbett
rotate: dreh rotier kipp / grad_ kopf hochkant flach
scale: skalier vergrößer verkleiner / größer kleiner höher breiter länger hoch_ breit_ lang_ größe prozent hälfte doppelt
move: verschieb schieb beweg rück / links rechts vorne hinten mitte
copy: kopier duplizier verdoppel verviel klon / kopie duplikat exemplar stück
mirror: ^spiegel_ spiegle_ spiegeln_ / spiegelbild
rename: umbenenn umzubenenn benenn nenn_ nenne_ / name_ namen_
split: ^teil_ ^teile_ bitte_teile_ aufteil zerleg trenne_ trennen_ trennst_ aufspalt / einzelne_objekte$ einzelne_teile$
merge: zusammenfüg zusammenfass verbinde_ verbinden_ vereinig kombinier gruppier verschmelz / objekte_zusammen$ teile_zusammen$ alles_zusammen$ sie_zusammen$
text: gravier schreib beschrift präg
shape: bohr / loch löcher würfel quader block zylinder kugel kegel ring_ sechseck öse_
orient: orientier ausricht richt / ausrichtung orientierung druckausrichtung
arrange: anordn ordne verteil arrangier sortier räum aufräum platzier / ordentlich
slice: slic schneide
save: speicher
export: exportier
pause: pausier halt_ halte_ anhalt stopp / paus
swap: wechs tausch / filamentwechsel farbwechsel filament weiterge
infill: füll infill
wall: wand wände wandlin perimeter außenw innenw
support: stütz support baumstütz
layer: schicht layer
brim: brim rand_
speed: geschwindigkeit schnell langsam tempo
place: unterstütz abstütz freihalt frei_von / ^kein ^nur ^keine ^nirgends erzeug generier nur_unter keine_stütz kein_stütz ohne_stütz blockier
cut: schneid zerschneid durchschneid abschneid halbier zersäg säg durchsäg teil_das teile_ zerteil trenn auftrenn durchtrenn spalt abtrenn trenn_ teil_die teil_den in_zwei_teile / mitte hälfte unten oben schnitt
side: link recht_ rechte vorder hinter seite rand_ vorn)"},
{"fr", true, R"(general: mets mettez mettre règl régl chang modif pass passe utilis choisi sélectionn prend prenez augment diminu baiss rédui monte_ montez active activer désactiv ajout donne ouvr ouvre allez fais faire remplac attribu appliqu coup définis définir rend_ rends va_à va_au va_sur je_veux je_voudrais il_m_en_faut bascul transfér reven revien imprim continu crée créer insèr insér charge_ charger fasse mett laiss monter_ lance_ lancer lancez
remove: supprim enlèv enlev retir efface effacer virer_
not: ne_ n_ pas_ jamais_
none: aucun
keep: pause changement_de support bordure brim jupe skirt radeau raft réglage
asking: quel combien pourquoi comment qu_est ^que ^quand ^où ^qui dois_je devrais faut_il puis_je peut_on à_quoi c_est_quoi ^y_a tu_crois lequel laquelle déjà j_ai_ hier_ dernière_fois je_ne_sais je_sais_pas peut_être oublié étaient est_déjà sont_déjà
asks: est_ce
polite: peux_tu pouvez_vous pourrais_tu pourriez_vous tu_peux vous_pouvez tu_pourrais vous_pourriez est_ce_que_tu_peux est_ce_que_vous_pouvez
colours: rouge bleu vert jaune noir blanc gris orange violet rose_ marron brun couleur
compare: compar rapide différence économ gagne moins_de plus_de consomm
filament: color peins peind / filament couleur bobine
profile: / profil préréglage matériau
bed: / plaque plateau
plate: / plateau plaque
rotate: tourn pivot retourn bascul incline inclinez coucher_ couchez_ couche_le / degré envers rotation à_plat debout
scale: agrandi rédui redimension échelle rétréci / grand petit haut_ large taille hauteur échelle haut moitié double
move: déplac décal boug gliss pouss recentr centrer centre_ avanc recul rapproch éloign / gauche droite devant arrière centre avant_
copy: copie_ copier copiez dupliqu clone cloner / copie duplicat exemplaire identique encore_un encore_une
mirror: symétrise / en_miroir un_miroir symétrie
rename: renomm nomme_ nommez_ appelle_ appelez_ rebaptis / nom_
split: sépare_ séparez_ séparer_ divise_ divisez_ diviser_ éclate_ éclater_ scinde_ scinder_ décompose_ décomposez_ décomposer_ / objets_séparés$ objets_distincts$ pièces_séparées$
merge: fusionn assemble_ assemblez_ assembler_ combine_ combinez_ combiner_ regroup joindre_ joins_ réunis_ réunir_ / un_seul_objet$
text: grave_ graver gravez écri inscri
shape: perce_ percer percez / trou cube bloc cylindre sphère boule cône anneau hexagone œillet
orient: orient / orientation sens_d_impression
arrange: arrang dispos organis range_ ranger rangez répart réorganis réarrang / disposition proprement
slice: tranch slic découpe découpez découper / découpage
save: enregistre_ enregistrez enregistrer_ sauvegarde_ sauvegardez sauvegarder_
export: exporte_ exportez exporter_
pause: arrêt stopp / pause
swap: chang pass remplac / filament changement
infill: rempliss infill
wall: paroi mur périmètre
support: support
layer: couche
brim: bordure brim
speed: vitesse vite rapide lent
place: souten / ^pas_de ^aucun ^seulement ^uniquement ^sans génér uniquement_sous seulement_sous pas_de_support aucun_support bloqu
cut: découp tranch_ sci sépar fend scind coupe coupez divise_ divisez diviser / deux moitié bas haut_ moitiés coupe
side: côté derrière bord_ arrière devant)"},
{"es", true, R"(general: pon_ ponga poner ponle ponlo cambi modific ajust usa_ usar use_ utiliz elig elij escog seleccion aument sub_ sube suba subir baj reduc reduz dismin activ desactiv añad agreg da_ dale dar_ abr ve_ vaya haz haga hacer aplic asign establec coloc quiero_que fij ponme pasa_ pása pasar quiero_ quiere necesito imprim deja_ dejar añade continúa sigue volver vuelve eleg habilit deshabilit
remove: elimin borr quit suprim sáca saca_ sacar
not: no_ nunca_ jamás_
unless: os_ um_ uma_ do_ em_ na_ ao_ com_ ~ã ~õ ~ç eixo_ meio_
none: ningún ninguna
keep: pausa cambio_de soporte borde brim falda skirt balsa raft ajuste
asking: qué cuál cuánt por_qué cómo cuándo dónde quién ^que ^como ^cual ^cuant ^cuando ^por_que debo_ debería_ deberia_ debemos hace_falta vale_la_pena conviene ^es_ ^está ^hay puedo_ ^si_ ^tengo_que se_puede puedo_imprimir última_vez ayer no_sé quizá olvid costaron he_borrado he_quitado ^ya_ ya_lo ya_la ya_he ya_borr ya_quit ya_elimin ya_está ya_estan crees_que
polite: puedes puede_ podrías podría_ me_pones quieres_ podéis ^me_
colours: roj azul verde amarill negr blanc gris naranja morad violet rosa_ marrón color
compare: compar rápid diferencia ahorr acaba_antes calcula
filament: colore pint / filamento color bobina
profile: / perfil preajuste material
bed: / placa bandeja plancha base_ cama
plate: / placa bandeja cama plato base_
rotate: gir rot_ rota_ rotar rote inclin volte tumb voltea dale_la_vuelta dar_la_vuelta / grado revés boca rotación
scale: escal agrand ampl reduc encog redimension / grande pequeñ alto_ ancho altura tamaño menor mayor mitad doble
move: muev mov despla desliz corre_ correr acerca centra_ centrar aleja / izquierda derecha delante atrás centro
copy: copia_ copiar copie dupli clon / copia duplicado unidad igual_ iguales otro_ otra_
mirror: refleja_ reflejar_ refleje_ / en_espejo un_espejo simetría
rename: renombra renombre cambia_el_nombre llama_ llámalo llámala nombra_ / nombre_
split: separa_ separar_ separe_ divide_ dividir_ divida_ descompon desglos / objetos_separados$ objetos_distintos$ piezas_separadas$
merge: fusiona_ fusionar_ fusione_ une_los une_las une_el une_la une_ambos une_todo une_estos une_estas unir_ combina_ combinar_ combine_ agrupa_ agrupar_ agrupe_ ensambla_ ensamblar_ ^junta_ juntar_ / un_solo_objeto$
text: graba_ grabar grabe_ escrib
shape: taladr perfor / agujero orificio cubo bloque cilindro esfera bola cono anillo hexágono argolla
orient: orient / orientación mejor_posición
arrange: organi orden distribu dispon coloca_todo acomod acomód / distribución ordenad quepan quepa
slice: lamin slic rebana corta_la_placa
save: guarda_el guarda_la guarda_esto guárda guardar_ salvar_
export: exporta_ exporte_ exportar_ expórta
pause: paus detén deten para_la_impresión / pausa
swap: cambi / filamento cambio
infill: rellen infill
wall: pared perímetr
support: soporte
layer: capa
brim: borde brim
speed: velocidad rápid lent
place: / ^sin ^nada_de ^solo ^sólo ^ningún genera nada_de solo_debajo solo_bajo sin_soport bloque fuera
cut: cort divid parte_ partir parta seccion secciona sierra serr separa_ separar separe sepáral / mitad abajo arriba corte
side: izquierd derech detrás atrás trasera delanter lado borde)"},
{"it", true, R"(general: metti metta mettere imposta cambi modific usa_ usare usi_ utilizz scegli scelga selezion aument alza_ alzare riduci ridurre riduca abbass diminu attiv disattiv aggiung dai_ dare_ apri vai_ fai_ faccia fare_ applic assegn passa passare port regol togli sostitu sposta rendi voglio vorrei servono stampa_con stampa_in stampa_senza stampare_con stampare_senza torna_ tornare continua_ seleziona inserisci carica_ mettimi abilit disabilit stampa_ porta_
remove: elimin rimuov cancell togli tolga togliere leva levare
not: non_ mai_
unless: ~ă ~ș ~ț
none: nessun
keep: pausa cambio_filamento cambio_di cambio_colore support brim bordo skirt raft impostazion
asking: quale quali_ quanto quanti quanta perché perche cosa_ ^che_ quando_devo ^quando dove_ chi_ dovrei dobbiamo ^è_ ^ha_ ^c_è conviene posso_ serve_ ^sono ha_senso ^come_ come_faccio come_posso come_si ^devo_ devo_usare devo_aument si_può già_ l_altra_volta ultima_volta ieri_ non_so forse dimenticat sono_stati ho_ ho_già ho_elimin ho_rimoss ho_tolto è_già sono_già secondo_te
polite: puoi_ può_ potresti potrebbe mi_puoi riesci ^mi_
colours: ross blu_ azzurr verd giall ner_ nero nera bianc grigi arancio viola rosa_ marron color
compare: confront paragon veloce differenza compar risparm consum meno più_
filament: color pittur / filamento colore bobina
profile: / profilo preset materiale
bed: / piatto piastra
plate: / piatto piastra
rotate: ruot gira_ girare girala giralo capovolg inclin ribalt appogg / gradi testa sottosopra rotazione di_piatto
scale: scala_ scalare scalalo ridimension ingrand rimpicciol ingrandisci / grande piccol alto_ alta_ largo dimension altezza metà doppio percento larga portare_il larghezza
move: spost muov centra_ centrare trascin avvicin allontan / sinistra destra avanti indietro centro
copy: copia_ copiare duplic clona / copia copie duplicat altra_ altro_ uguale uguali di_questi
mirror: specchia_ specchiare_ ^specchi_ rifletti_ riflettere_ / a_specchio speculare
rename: rinomin chiama_ chiamalo_ chiamala_ nomina_ / nome_
split: separa_ separare_ dividi_ dividere_ scomponi_ scomporre_ suddividi_ suddividere_ / oggetti_separati$ oggetti_distinti$ parti_separate$
merge: unisci_ unire_ uniscili_ fondi_ fondere_ combina_ combinare_ raggruppa_ raggruppare_ assembla_ assemblare_ accorpa_ / un_solo_oggetto$ un_unico_oggetto$
text: incidi_ incidere scrivi scrivere
shape: fora_il fora_la fora_lo fora_al forare trapan / foro_ fori_ buco cubo blocco cilindro sfera cono anello esagono occhiello
orient: orient / orientamento posizione_migliore
arrange: dispon organizz ordina sistem distribu riordin / ordinat disposizione
slice: slic affett
save: salva_il salva_la salva_lo salvalo salvami salvare_
export: esporta_ esportare_ esportalo esportami
pause: ferma_ fermare fermati interromp / pausa
swap: cambi passa sostitu / filamento cambio
infill: riempiment infill
wall: paret perimetr mur
support: support
layer: layer strat
brim: brim bordo
speed: velocità veloc lent
place: / ^niente ^nessun ^solo ^senza ^soltanto gener solo_sotto niente_support nessun_support senza_support blocc ^via_
cut: tagli divid dimezz sega_ segar sezion spacc separa_ separare separi separal / metà basso alto taglio
side: sinistr destr retro dietro davanti fronte lato bordo)"},
{"pt_BR", true, R"(general: coloc coloque ponha põe bota bote mud alter ajust use_ usa_ usar utiliz escolh selecion aument reduz diminu baix suba_ sobe ative ativa desativ deslig lig_ ligue ligar adicion acrescent dê_ dá_ abr vá_ vai_para faça faz_ fazer aplic atribu defin deix troc troque pass quero_que quero_ preciso_de reorganiz imprim volta_ voltar volte continue_ pôr_ pra_ insir carreg joga_ mais_um mais_uma habilit desabilit cria_ criar crie liga_ muda
remove: remov exclu apag delet tir elimin
not: não_ nao_ nunca_ jamais_
none: nenhum
keep: pausa troca_de suporte borda brim saia skirt raft jangada configuraç
asking: qual quais quanto quanta por_que por_quê porque o_que ^que_ quando_devo ^quando onde_ quem_ devo_ deveria_ devia_ precisa_ vale_a_pena ^é_ ^está ^tem_ ^há posso_ compensa será_que faz_sentido será ^como_ como_eu como_faço como_posso ^eu_preciso dá_para_imprimir dá_pra_imprimir já_ ontem última_vez na_dúvida não_sei talvez esqueci foi_ fiquei já_está já_estão você_acha acha_que
polite: você_pode pode_ poderia consegue dá_para_você tem_como_você dá_pra dá_para você_consegue consegue_
colours: vermelh azul verde amarel pret_ preto preta branc cinza laranja rox_ roxo roxa violeta rosa_ marrom cor_ cores_
compare: compar rápid diferença econom menos mais_
filament: pint color / filamento cor_ cores_ bobina
profile: / perfil predefinição material
bed: / placa mesa base_ chapa
plate: / placa mesa bandeja
rotate: gir rotac rode_ inclin vir_ vire vira_ virar tomb deita rotacion / graus cabeça rotação deitad
scale: escal ampli redimension aument reduz encolh / maior menor alto_ altura largura tamanho grande metade dobro deixo_maior
move: mov desloc arrast empurr joga centraliz / esquerda direita frente trás centro
copy: copi duplic clon / cópia copia_ copias unidades igual_ mais_um
mirror: espelhe_ espelhar_ espelha_ refletir_ reflita_ / em_espelho
rename: renome chama_ chame_ nomei / nome_
split: separe_ separar_ separa_ divida_ dividir_ divide_ desmembr decompor_ decomponha_ / objetos_separados$ objetos_distintos$ peças_separadas$
merge: una_os una_as una_o_ una_todos una_todas una_estes una_estas unir_ unifique_ unificar_ mescle_ mesclar_ combine_ combinar_ junte_ juntar_ agrupe_ agrupar_ funda_ fundir_ / um_só_objeto$ um_único_objeto$
text: grave_ gravar grava_ escrev
shape: fure_ furar fura_ perfur / furo buraco cubo bloco cilindro esfera bola cone_ anel hexágono argola
orient: orient / orientação melhor_posição
arrange: organi arrum dispo distribu arranj orden ajeit reorganiz / organizad distribuição
slice: fati slic
save: salve_ salvar_ salva_o salva_a grava_o gravar_o
export: exporte_ exporta_ exportar_
pause: paus para_a_impressão pare_a_impressão parar_a / pausa
swap: troc mud / filamento troca
infill: preench infill
wall: pared perímetr
support: suporte
layer: camada
brim: borda brim aba_
speed: velocidade rápid lent
place: / ^sem ^nada_de ^só ^somente ^apenas ^nenhum gera só_embaixo só_debaixo sem_suport nada_de_suport bloque
cut: cort divid serr parta_ partir seccion separa_ separar separe / metade meio baixo cima corte
side: esquerd direit trás frente traseir lado borda)"},
{"sv", true, R"(general: sätt ställ ändra gör_ använd välj öka höj_ höja sänk minska aktivera inaktivera avaktivera slå_ stäng_av lägg ge_ byt öppna gå_till ta_ skapa justera växla sätta jag_vill jag_behöver kör_ köra skriv_ut fortsätt ställ_om placera infoga ladda krymp ha_ sätt_in höj
remove: ta_bort ta_väck radera avlägsna plocka_bort släng bort_med
not: inte_ ej_ aldrig_
none: ingen_ inga_ inget_
keep: paus filamentbyte färgbyte stöd support brim skirt raft inställning
asking: vilk vad_ hur_ varför när_ska ^när var_är vem_ borde_jag ska_jag bör_jag kan_jag kan_man lönar ^är_ ^har_ behöver_jag ^behöv ^behöver måste_jag varf ^finns om_det_är redan_ igår förra_gången senast_ vet_inte kanske glömde brukar råkade jag_råkade redan
polite: kan_du kan_ni skulle_du skulle_ni vill_du
colours: röd blå grön gul svart vit_ vita vitt grå orange lila rosa brun färg rött grönt gult
compare: jämför snabb skillnad minst mest
filament: färga måla / filament färg
profile: / profil förinställning material filamentprofil processprofil
bed: / platta plattan plattyp byggplatta skiva byggplattan
plate: / platta plattan byggplatta plåt
rotate: rotera vrid vänd snurra luta tippa lägg_ned / grader upp_och_ner platt
scale: skala förstora förminska krymp / större mindre högre bredare hög_ högt bred_ storlek procent hälften dubbla
move: flytta skjut förflytta centrer dra_ placera / vänster höger framåt bakåt mitten mitt_på
copy: kopiera duplicera klona / kopi exemplar dubblett likadan stycken
mirror: spegla_ spegelvänd / spegelbild
rename: byt_namn döp_ döpa_ ^kalla_ namnge / namn_ namnet_
split: separera_ dela_upp dela_ sära_ uppdela_ / separata_objekt$ enskilda_objekt$ separata_delar$
merge: slå_ihop slå_samman sätt_ihop sammanfoga förena_ gruppera_ kombinera_ foga_ihop / till_ett_objekt$
text: graver skriv_ skriva_
shape: borra / hål kub_ block cylinder klot sfär kon_ ring_ sexkant ögla
orient: orientera rikta autoorient / orientering bästa_läge utskriftsläge
arrange: ordna arrangera placera fördela organisera sortera sprid städa_upp / prydligt snyggt
slice: slic skiva_ bered_ skär
save: spara_projektet spara_filen spara_det spara_den spara_allt
export: exportera_
pause: pausa stoppa_utskrift stanna / paus
swap: byt växla / filament filamentbyte färgbyte
infill: ifyllnad fyllnad infill fyllning
wall: vägg
support: stöd support trädstöd
layer: lager skikt
brim: brim kant
speed: hastighet snabb långsam
place: stötta / ^inget ^inga ^bara ^endast ^ingen gener skapa enbart_under bara_under inget_stöd inga_stöd blocker
cut: skär kapa_ klipp dela_ såga halver snitt skilj_ skilja / mitten hälft nederst överst snitt
mm: millimetr
side: vänst högra baktill bakifrån framtill framifrån bakre främre sida kant_)"},
{"ro", true, R"(general: pune pun_ puneți seteaz seta_ setați schimb modific folos utiliz alege aleg_ alegeți selecteaz mărește măriți mări_ crește creșt redu_ reduce reduceți scade scădeți micșor activeaz activa dezactiv opreș oprește pornește adaug dă_ dați fă_ faceți deschid mergi aplic atribui ajust treci trece vreau_să pornești vreau_ select adăug inserea insera întoarce_te imprim printeaz printați continu setez setezi opri pornest încarc pui_ am_nevoie_de
remove: șterg elimin scoate scoateți îndepărt înlătur scoți dă_jos
not: nu_ niciodată_
unless: nu$ kör_ den_ det_ och_ alla_ nu_de_ nu_het_ nu_alle_ nu_alles_ nu_een_ nu_op_
none: niciun nicio_
keep: pauz schimbarea schimbare suport brim bordur skirt raft setar suporț
asking: care_ ce_ cât câte_ câți de_ce cum_ când_ unde_ cine_ ar_trebui merită pot_să_ ^pot_ ^este ^e_ ^are ^sunt oare ^trebuie_să se_poate_imprima am_șters deja ieri_ ultima_dată data_trecută nu_știu poate_ că_ am_uitat
polite: poți puteți ai_putea ați_putea se_poate_să
colours: roș albastr verde verzi galben negr alb_ alb gri_ portocali mov_ roz_ maro culoar
compare: compar rapid diferenț econom
filament: color vops / filament culoar
profile: / profil presetare material
bed: / placa placă plăc pat_ patul
plate: / placa placă plăc pat_ patul
rotate: rot_ rote roti întoarc răsuc înclin răstoarn culcă cu_susul / grade sus_ răsturn rotire plat
scale: scal mărește mări micșor redimension / mare_ mic_ înalt înălțime lățime dimensiun jumătate dublu
move: mut_ mută mutaț mutați mute deplas gliseaz muți centra trage trageți apropi / stânga dreapta față spate centru mijloc
copy: copiaz copia_ duplic clon multiplic copiez copiezi copii / copie copii duplicat bucăți la_fel
mirror: oglindește_ oglindești_ oglindi_ oglindiți_ / în_oglindă
rename: redenum numește_ denumește_ / nume_ numele_
split: separă_ separați_ separi_ separa_ împarte_ împărți_ împărțiți_ descompune_ / obiecte_separate$ obiecte_distincte$
merge: unește_ uniți_ unești_ uni_ combină_ combina_ combinați_ îmbină_ grupează_ grupa_ grupați_ contopește_ / singur_obiect$
text: gravea scrie_ scrieți
shape: găureș găuriți / gaură gaura orificiu cub_ bloc_ cilindru sfer con_ inel hexagon
orient: orient / orientare cea_mai_bună_poziție
arrange: aranj ordon organiz distribui așaz așeaz așez / ordonat ordine
slice: felia slic secțion feli
save: salvează salvați
export: exportă exportați
pause: oprește_printarea oprește_imprimarea / pauz
swap: schimb treci / filament schimbare
infill: umpl infill
wall: peret pereț perimetr
support: suport suporț
layer: strat straturi
brim: brim bordur
speed: vitez rapid lent încet
place: / ^fără ^niciun ^doar ^numai gener doar_sub fără_suport bloc
cut: tai_ taie tăia tăi_ secțion împart împărț despic separă separa_ separați separi_ / jumăt jos sus tăietur două
side: stâng drept spate față latur partea margin)"},
{"cs", true, R"(general: nastav změň změn dej_ dejte dát použij použít použijte vyber zvol zvyš zvýš sniž sníž zmenš zvětš zapn vypn aktivuj deaktivuj přidej přidat přidejte otevř přejdi přejdě přepn uděl uprav přiřaď vyměň nahraď umíst vlož chci vytvoř povol zakaž tiskni tisknout vytiskni polož nech_ať_je potřebuju_aby vybr potřebuj zakáž
remove: odstraň odeber odebr smaž vymaž smaz vyhoď zruš odstran dej_pryč vyhod
not: ne_ nikdy_ nechci_
none: žádn
keep: pauz pozastav výměn podpor podpěr brim okraj skirt raft límec nastavení
asking: jak jaký jaká jaké kolik proč kdy_ kde_ kdo_ který která které měl_bych měla_bych máme_ ^je_ ^jsou ^má_ musím vyplatí ^dá_se mohu_ můžu_ stojí_za zda_ jestli ^jak_ jak_mám jak_to jak_se ^mám_ ^co_ co_je co_se už_jsem jsem_už minule včera naposled nevím možná zapomněl už_žádn už_je už_jsou
polite: můžeš můžete mohl_bys mohla_bys mohl_byste mohli_byste šlo_by dokážeš
colours: červen modr zelen žlut čern bíl šed oranžov fialov růžov hněd barv
compare: porovn srovn rychlejš rozdíl úspor déle kratš
filament: obarv nabarv přebarv / filament barv strun
profile: / profil přednastav předvolb materiál
bed: / podložk deska desk
plate: / podložk desk plat
rotate: otoč otáč rotuj natoč převrať překlop nakloň obrať pootoč pootáč / stup° stupň hlavou naplocho rotac naležato
scale: škáluj zvětš zmenš změň_velikost / větší menší vyšší výšk_na velikost měřítk vysok širok
move: posuň posun přesuň přesun přisuň / doleva doprava dopředu dozadu střed vlevo vpravo
copy: zkopír kopíruj duplik naklonuj klonuj / kopi duplikát kus_ kusy kusů další_
mirror: zrcadli_ zrcadlit_ ozrcadl / zrcadlově
rename: přejmenu pojmenu nazvi_ nazvěte_ / název_ jméno_
split: rozděl_ rozdělit_ rozdělte_ rozlož_ oddělit_ odděl_ rozpoj_ / samostatné_objekty$ jednotlivé_díly$
merge: spoj_ spojit_ spojte_ sluč_ slouč_ sloučit_ slučte_ sjednoť_ sjednotit_ seskup_ seskupit_ zkombinuj_ / jednoho_objektu$
text: vyryj vyrýt napiš napsat
shape: vyvrt vrtej / otvor dír krychl kvádr blok válec válc koul kužel prsten krouž šestiúheln očko
orient: orientuj zorientuj natoč_automat zorientovat orientovat co_nejlíp / orientac tiskly tisklo
arrange: uspořád rozmíst srovnej rozlož seřaď zarovnej poskládej přesklád přerovn / uspořádán
slice: slic nařež nakrájej rozřež naslic
save: ulož
export: exportuj exportovat vyexportuj
pause: pozastav zastav / pauz
swap: vyměň změň přepn / filament výměn barv
infill: výplň výpln infill
wall: stěn obvod perimetr
support: podpor podpěr
layer: vrstv
brim: brim okraj límec
speed: rychl pomal
place: podepř / ^žádn ^bez ^jen ^pouze vygener jen_pod žádné_podp žádných_podp blok zablok
cut: rozřízn rozřež řízn přeřízn přeřež odřízn uřízn řež rozděl rozpůl rozpul rozsekn přepůl odděl / půlk polovin spodní horní řez
side: lev prav zezadu zepředu zadní přední stran okraj)"},
{"pl", true, R"(general: ustaw zmień zmien zmieni daj_ dać użyj użyć wybierz wybrać zwiększ zmniejsz podnieś obniż włącz wyłącz aktywuj dezaktywuj dodaj dodać otwórz otworzyć przejdź przełącz zrób zrobić przypisz zastosuj nadaj dostosuj zamień umieść połóż wstaw przenieś chcę potrzebuję wrzuć wrzucić załaduj niech uruchom zrezygnuj drukuj drukować stwórz utwórz powinien_mieć dobierz ustawić potrzebuj wydrukuj poproszę
remove: usuń usun usuw skasuj kasuj wywal wyrzuć zlikwiduj pozbądź skasow
not: nie_ nigdy_
none: żadn
keep: pauz wstrzym zmianę_ zmiany_ zmiana_ podpor podpór support brim obwódk skirt raft tratw ustawieni
asking: jak_ jaki jaka_ jakie jaką ile_ dlaczego czemu kiedy_ gdzie_ kto_ co_ który która_ które_ powinienem powinnam powinniśmy czy_warto czy_mam czy_powin czy_to czy_jest czy_ta czy_ten czy_trzeba czy_muszę czy_mogę warto_ muszę ^jest_ opłaca czy_potrzeb co_mam ^potrzebne ^potrzebna ^potrzebny już_ wczoraj ostatnio poprzednim nie_wiem zapomnia ^może_
asks: ^czy_
polite: czy_możesz czy_mógłbyś czy_mogłabyś czy_mógłby czy_mogłaby możesz mógłbyś mogłabyś proszę czy_może_pan mogłaby_pani mógłby_pan
colours: czerwon niebiesk zielon żółt czarn biał szar pomarańcz fiolet różow brązow kolor
compare: porówn szybciej szybsz różnic oszczędn zestaw
filament: pomaluj pokoloruj zabarw / filament kolor
profile: / profil ustawienie_wstępn materiał
bed: / płyt płyc stół stołu
plate: / płyt płyc stół stole
rotate: obróć obroc obrać obróc odwróć przekręć przechyl połóż_na przekręc / stopni głow obrót płasko
scale: skaluj przeskaluj powiększ pomniejsz zmniejsz zwiększ / większ mniejsz wyższ rozmiar wysoko szeroko szerokoś procent
move: przesuń przesun przenieś przenies przestaw / lewo prawo przodu tyłu środ
copy: skopiuj kopiuj zduplik duplikuj sklonuj powiel / kopi duplikat egzemplarz takich sztuk
mirror: odbij_ odbić_ / lustrzan
rename: zmień_nazwę nazwij_ przemianuj zmienić_nazwę / nazwę_
split: rozdziel_ rozdzielić_ podziel_ podzielić_ rozłóż_ rozbij_ / osobne_obiekty$ oddzielne_obiekty$
merge: połącz_ połączyć_ scal_ scalić_ zgrupuj_ zgrupować_ złóż_ / jeden_obiekt$
text: wygraweruj graweruj napisz napisać
shape: wywierć wierć / otwór otwor dziur sześcian blok walec walc kulę kula stożek pierścień sześciokąt oczko uszko
orient: zorientuj orientuj zorientow orientow / orientacj najlepsz
arrange: rozmieść ułóż rozłóż uporządkuj rozstaw poukładaj rozplanuj rozłoży poukład / równo
slice: potnij pokrój slic tnij pociąć potnijcie / cięci
save: zapisz zapisać
export: eksportuj wyeksportuj eksportować
pause: wstrzym zapauzuj zatrzymaj / pauz pauzę
swap: zmień wymień przełącz zamień / filament zmian kolor
infill: wypełnieni infill
wall: ścian obrys
support: podpor podpór support
layer: warstw
brim: brim obwódk
speed: prędkoś szybk wolni szybciej
place: podeprz podpieraj / ^bez ^żadn ^tylko ^wyłącznie wygener generuj tylko_pod bez_podp żadnych_podp blokuj zablok
cut: przetn przeci rozetn rozci tnij potnij odetn odci podziel przepoł rozdziel przepił oddziel / pół połow dół dołu spód górn cięcie
side: lew praw tył przód przod stron krawędz bok_ boku)"},
{"uk", true, R"(general: встанов постав зміни змінити змініть зроби зробіть дай_ дайте використ вибер обер збільш зменш підвищ підніми зниз понизь увімкн ввімкн вимкн активуй деактивуй додай додати додайте відкри перейди перемкн признач застосу заміни замініть налашту поклад поміст виставте вистав треба_ створи створіть запуст викон підбер хай_ нехай_ друку поставте завантаж покласти застосуй хочу обра обрати надрукуй
remove: видал прибер прибрати вилуч зітри стерти викинь
not: не_ ніколи_
none: жодн
keep: пауз зміну_ зміна_ підтримк опор кайм brim юбк спідниц skirt рафт raft плот налаштуван підтрим блокувальн
asking: як_ який яка_ яке_ які_ яку_ скільки чому навіщо коли_ де_ хто_ що_ чи_варто чи_треба чи_потріб чи_є чи_можна чи_слід чи_мені варто_ маю_ ^це_ потрібно_ли вже_ вчора минулого_разу не_знаю може_бути мабуть забув забула уже_розділ вже_розділ уже_є вже_є уже_розріз вже_розріз я_відріз я_розріз
asks: ^чи_
polite: чи_можеш чи_можете чи_міг чи_могли можеш можете міг_би могли_б можна_ не_міг
colours: червон син_ синій синю сині блакитн зелен жовт чорн біл сір оранжев помаранч фіолет рожев коричн колір кольор
compare: порівн швидше різниц економ
filament: пофарбу розфарбу забарв / філамент колір кольор пруток
profile: / профіл пресет матеріал процес
bed: / пластин плит стіл столу
plate: / пластин плит стіл столі пластину
rotate: поверни повернути поверніть оберн обертай переверн нахили розверн / градус догори обертан плазом
scale: масштаб збільш зменш / більш менш висот розмір заввишки ширин відсот
move: перемі пересун зсунь посунь зруш зсун перенес / ліворуч праворуч вліво вправо вперед назад центр
copy: копіюй скопіюй скопіюв дублю продублю клону / копі дублікат екземпляр таких штук коліщат
mirror: віддзеркал / дзеркально
rename: переймен назви_ назвіть_ назвати_ / назву_ ім_
split: розділи_ розділити_ розділіть_ роз_єднай роз_єднати розбий_ розбийте_ розбити_ поділи_ поділити_ / окремі_об_єкти$
merge: об_єднай об_єднати з_єднай_ з_єднайте_ з_єднати_ злити_ згрупуй_ згрупувати_ / один_об_єкт$
text: вигравіруй гравіруй напиши написати
shape: просвердли свердли / отвір отвор дірк куб блок циліндр сфер кулю куля конус кільц шестикут вушко
orient: орієнту зорієнту автоорієнт / орієнтац положення автоорієнт
arrange: розміст розстав впорядкуй розклад упорядкуй розташу розкласти / рівно акуратно
slice: наріж нарізати поріж слайс / нарізк
save: збережи зберегти збережіть
export: експортуй експортувати експортуйте
pause: призупин зупини / пауз
swap: зміни змінити змініть заміни перемкн / філамент зміну
infill: заповнен infill
wall: стін периметр
support: підтримк опор підтримок
layer: шар
brim: кайм brim
speed: швидк повільн
place: підпер підіпр / ^без ^жодн ^лише ^тільки згенер генер лише_під тільки_під без_підтрим блоку заблоку
cut: розріж розріз переріж поріж наріж відріж зріж різати поділ розділ розпил відокрем / навпіл половин знизу зверху
mm: мм_ міліметр
side: лів прав ззаду спереду задн передн бік бок сторон край)"},
{"ru", true, R"(general: установ постав измени изменить сделай сделать дай_ дайте использ выбер выбра увелич уменьш повыс подним сниз понизь включ выключ отключ активир деактивир добав откро открыть перейди перейти переключ назнач примени замени заменить настрой настроить полож размест выстав смени поменя поставьте загруз запуст выполн подбер печата пусть созда поменяйте нужно_ хочу запрет напечата снизь напечат
remove: удал убер убрать сотр стереть выкин
not: не_ никогда_
none: ни_од
keep: пауз смену_ смена_ смены_ поддержк опор кайм brim юбк skirt рафт raft подложк настройк поддерж блокировщ
asking: какой какая какое какие какую сколько почему зачем когда_ где_ кто_ что_такое ^что_ стоит_ли нужно_ли надо_ли есть_ли должен_ли можно_ли ^это_ чем_ имеет_ли ^как_ как_лучше как_сделать как_убрать как_мне как_удал уже_ вчера прошлый_раз в_прошлый не_знаю может_быть наверное забыл уже_раздел уже_разрез уже_есть я_отрезал я_разрезал
asks: ли_
polite: можешь можете мог_бы могли_бы не_мог можно_
colours: красн син_ синий синю синие синяя голуб зелен зелён желт жёлт черн чёрн бел сер_ серый серую оранжев фиолет розов коричн цвет
compare: сравни быстрее разниц эконом
filament: покрас раскрас перекрас / филамент цвет пруток
profile: / профил пресет материал процесс
bed: / пластин плит стол
plate: / пластин плит стол
rotate: поверн поворач вращай переверн накло разверн / градус вверх_ногами поворот плашмя
scale: масштаб отмасштаб увелич уменьш / больше меньше высот размер ширин поменьше побольше процент
move: перемест сдвин передвин подвин перетащи смест перенес / влево вправо вперёд вперед назад центр
copy: копируй скопир дублир продублир клонир / копи дубликат экземпляр таких штук
mirror: отрази_ отразить_ отразите_ отзеркал / зеркально
rename: переимен назови_ назовите_ назвать_ / имя_ название_
split: раздели_ разделить_ разделите_ разъедини разбить_ разбей_ разбейте_ / отдельные_объекты$
merge: объедини_ объединить_ объедините_ соедини_ соединить_ соедините_ сгруппируй_ сгруппировать_ слей_ слить_ скомбинируй_ / один_объект$
text: выгравируй гравируй напиши написать
shape: просверли сверли / отверсти дырк куб блок цилиндр сфер шар_ конус кольц шестигранник ушко петельк
orient: ориентир сориентир автоориент / ориентац положен автоориент лучше_для_печати
arrange: расстав располож размест упорядоч разлож распредел / ровно аккуратно
slice: нареж нарезать порежь слайс / нарезк
save: сохрани сохранить сохраните
export: экспортируй экспортировать экспортируйте
pause: приостанов останови / пауз
swap: смени сменить поменя замени переключ / филамент смен пластик
infill: заполнен infill инфилл
wall: стен периметр
support: поддерж опор
layer: сло
brim: кайм brim
speed: скорост быстр медлен
place: подопр подпер / ^без ^никак ^только ^лишь сгенерир генерир только_под без_поддерж блокир заблокир
cut: разреж разрез перереж порежь отреж отрез срежь режь разрезать раздел распил отдел отделить / пополам половин снизу сверху разрез
mm: мм_ миллиметр
side: лев прав сзади спереди задн передн сторон бок край)"},
{"hu", true, R"(general: állít állíts legyen tedd tegye tegyél módosít változtat használ válas válaszd válts vált_ váltás növel csökkent emel kapcsol aktivál inaktivál adj_ adja add_ hozzá nyis nyit menj cserél csináld csinálj helyez rakd rakj kapcsold tölts ugorj készít keresd váltsd szúr nyomtatni_ nyomtass nyomtasd vegyél hagyj szeretn csökkents növeld választ változtas váltan csinál venni_ rakni_ tenni_ hozzáad állítan beállít engedélyez tilts letilt rendeld vedd_ vegye_ kérek kell_
remove: töröl távolíts eltávolít vedd_ki vegye_ki vedd_le szed dobd távolít
not: ne_ nem_ soha_
none: semm
keep: szünet filamentcser színcser filamentvált támas tám_ brim perem skirt raft tutaj beállítás
asking: hogyan mi_ mit_ mennyi miért mikor_ hol_ melyik milyen hány_ kell_e érdemes szükséges ^van_ ^ez_ kellene_ lehet_e meddig mire_ jó_ötlet már_ tegnap múltkor legutóbb sajnos nem_tudom talán elfelejt
polite: tudnád tudod_ megtennéd kérlek tudná_ meg_tudnád el_tudnád át_tudnád tudná tudnál tudna_ el_tudn
colours: piros vörös kék zöld sárg feket fehér szürk narancs lila rózsaszín barna szín
compare: hasonlít gyorsabb különbség takarék vesd_össze időkülönbség időt_nyer
filament: színezd fesd / filament szín színét
profile: / profil előbeállít anyag filamentet folyamat
bed: / tálc tárgyasztal lemez lap_ lapot lapra tárgyasztalt
plate: / tálc tárgyasztal lemez
rotate: forgas forgat fordít dönts dönt_ billent fektes / fok fejjel forgatás lapjára
scale: méretez átméretez nagyít kicsinyít / nagyobb kisebb magas méret széles százalék kisebbre nagyobbra
move: mozgas mozgat told_ tolja csúsz helyezd_át vidd tedd_a arrébb / balra jobbra előre hátra közép
copy: másol másold duplikál klónoz sokszoroz / másolat példány ilyen_ hiányzó darab_kell
mirror: tükrözd_ tükrözni_ tükrözze_ tükrözzük_ / tükörkép
rename: nevezd átnevez nevezze_ hívd_ / nevét_ nevet_
split: válaszd_szét szétválaszt bontsd_ szétbontani_ oszd_fel oszd_szét / külön_objektumokra$
merge: egyesítsd_ egyesíteni_ egyesítse_ olvaszd_össze összeolvasztani_ kapcsold_össze csoportosítsd_ csoportosítani_ illeszd_össze / egyetlen_objektummá$
text: gravíroz írd_ írj_ vésd
shape: fúrj_ fúrd_ / lyuk furat kock tömb henger gömb kúp gyűrű hatszög
orient: tájol orientál / tájolás helyzet
arrange: rendez elrendez oszd pakold rendezze / rendezett szépen
slice: szelet slic
save: mentsd mentse_ mentsük
export: exportáld exportálja exportáljuk
pause: szüneteltes állítsd_meg állj_meg / szünet
swap: cserél válts vált_ / filament filamentcser
infill: kitöltés infill kitölt sűrűség
wall: fal_ fala falak falvast falsz
support: támas alátám
layer: réteg
brim: brim perem
speed: sebesség gyors lass
place: támaszd / ^ne_legyen ^csak ^semmi ^nincs_szükség generál csak_a_ ne_legyen blokkol letilt
cut: vágd vágj vágja kettévág levág szétvág elvág felez fűrész oszd_ szeletel_ket darabol választ_szét leválaszt választani részre / félbe ketté fele alj tetej vágás
side: bal_ jobb hátul elöl elölről hátsó első_ oldal szél)"},
{"el", true, R"(general: βάλε βάλτε βάλει ρύθμι όρισ άλλαξ αλλάξ κάνε κάντε κάνει χρησιμοποί διάλεξ επίλεξ επιλέξ αύξησ αυξήσ μείωσ μειώσ ανέβασ κατέβασ χαμήλωσ ενεργοποί απενεργοποί πρόσθεσ προσθέσ δώσ άνοιξ ανοίξ πήγαιν τοποθέτ εφάρμοσ θέσ γύρνα_στο αντικατάστ άναψ σβήσε_τ θέλω_να φτιάξ δημιουργ ενεργοποι απενεργοποι χρησιμοποι ορίσ εκτελέσ φόρτωσ φορτώσ γυρίσ κλείσ τυπών τύπωσ θέλω_ τοποθετήσ τοποθετ να_έχει γύρνα_στ ξεκίνα χρειάζομαι κάν
remove: αφαίρεσ αφαιρέσ διάγραψ διαγράψ σβήσ βγάλε βγάλτε πέτα_
not: μη_ μην_ δεν_ ποτέ_
none: κανένα_ καμία_
keep: παύση παύσ αλλαγή_ αλλαγής στήριξ υποστήριξ υποστηρίγμ στηρίγμ brim χείλος skirt raft ρυθμίσ στηριγμ αποκλεισμ
asking: πώς_ πως_ ποιο ποια_ ποιος ποιες πόσ γιατί πότε_ πού_ τι_ πρέπει_να αξίζει να_αυξήσω ^είναι ^έχει συμφέρει μήπως έχω_ήδη ήδη_ χθες την_τελευταία_φορά δεν_ξέρω ίσως ξέχασα
polite: μπορείς μπορείτε θα_μπορούσ μπορεις γίνεται_να
colours: κόκκιν μπλε_ πράσιν κίτριν μαύρ λευκ άσπρ γκρι πορτοκαλ μωβ_ μοβ_ ροζ_ καφέ χρώμα
compare: σύγκριν συγκρίν γρήγορ διαφορά οικονομ
filament: χρωμάτισ βάψ / νήμα νήματ filament χρώμα
profile: / προφίλ υλικ
bed: / πλάκα πλάκας πλατφόρμα επιφάνεια κλίν πλακ
plate: / πλάκα πλάκας πλατφόρμα κλίν
rotate: περίστρεψ περιστρέψ γύρισ γυρίσ γύρνα στρίψ αναποδογύρ γείρ ξάπλωσ ξαπλώσ στρέψ / μοίρες ανάποδα περιστροφή όρθι επίπεδη_πλευρά
scale: κλιμάκωσ μεγάλωσ μεγαλώσ μίκρυν μικρύν σμίκρυν μεγέθυν / μεγαλύτερ μικρότερ ύψος ψηλ μέγεθος πλάτος
move: μετακίνησ μετακινήσ μετάφερ μεταφέρ σπρώξ μετατόπ μετατοπ μετέφερ / αριστερά δεξιά μπροστά πίσω κέντρο
copy: αντίγραψ αντιγράψ κλωνοποί διπλασίασ / αντίγραφ διπλότυπ τεμάχια τέτοια τέτοιους
mirror: καθρέφτισ καθρεφτίσ αντικατόπτρισ / κατοπτρικ
rename: μετονόμασ μετονομάσ ονόμασ ονομάσ / όνομα_
split: χώρισε_ χωρίσεις_ χωρίσετε_ διαχώρισε_ διαχωρίσεις_ διαίρεσε_ διαιρέσεις_ / ξεχωριστά_αντικείμενα$
merge: ένωσε_ ενώσεις_ ενώσετε_ συγχώνευσε_ συγχωνεύσεις_ συνδύασε_ συνδυάσεις_ ομαδοποίησε_ ομαδοποιήσεις_ / ένα_αντικείμενο$
text: χάραξε χαράξτε γράψε γράψτε
shape: τρύπησε τρυπήστε / τρύπα τρύπες οπή κύβο μπλοκ κύλινδρο σφαίρα κώνο δακτύλι δαχτυλίδι κρίκο εξάγωνο
orient: προσανατόλισ προσανατολίσ / προσανατολισμ καλύτερη_θέση
arrange: τακτοποί διάταξ διατάξ οργάνωσ κατάνειμ στοίχισ άπλωσ απλώσ τοποθετήστ σε_τάξη χωράνε / διάταξη τακτοποιημέν
slice: τεμάχισ τεμαχίσ κόψε κόψτε slic / τεμαχισμ
save: αποθήκευσε αποθηκεύστε
export: εξήγαγε εξάγετε
pause: σταμάτ / παύση παύσ
swap: άλλαξ αλλάξ γύρνα / νήμα filament αλλαγή χρώματος κόκκινο χρυσ
infill: γέμισμ πλήρωσ infill γεμίσμ
wall: τοίχ τοιχώμ περίμετρ τοιχωμ περιγράμμ
support: στήριξ υποστήριξ υποστηρίγμ στηρίγμ supports στηριγμ
layer: στρώμ στρώσ επίπεδ επιπέδ
brim: brim χείλος
speed: ταχύτητ γρήγορ αργ
place: στήριξε / ^χωρίς ^καθόλου ^κανένα ^μόνο ^όχι μόνο_κάτω δημιουργ χωρίς_στηρ μπλόκαρ μπλοκάρ αποκλεισ
cut: κόψ κόβ χώρισ διαίρεσ πριόνισ τεμάχισ χωρίσ / μέση δύο μισ κάτω πάνω τομή κοπή
mm: χιλιοστ
side: αριστερ δεξι πίσω μπροστ πλευρ άκρη)"},
{"tr", true, R"(general: ayarla değiştir yap_ yapın yapar yapabilir kullan seç arttır artır azalt düşür yükselt etkinleştir devre_dışı aç_ açın açar kapat ekle ver_ verin uygula ata_ geç_ geçin geçir koy_ koyun koyar getir çıkar al_ olsun git_ koyabil yapabil ayarlay yükle oluştur getirin basabil çevir indir lazım bul_ yapıştır bas_ basın
remove: sil_ kaldır çıkar at_ silin_ siler_ silebil silmek_ silelim
not: silme_ kaldırma_ çıkarma_ taşıma_ döndürme_ çevirme_ kesme_ bölme_ kopyalama_ çoğaltma_ büyütme_ küçültme_ ölçekleme_ ölçeklendirme_ değiştirme_ yapma_ koyma_ ekleme_ ayarlama_ kullanma_ boyama_ birleştirme_ ayırma_ dilimleme_ yerleştirme_ dizme_ açma_ kapatma_ artırma_ azaltma_ atma_ etme_ verme_ oynatma_ uygulama_ seçme_ ~meyin ~mayın ~meyelim ~mayalım asla_ sakın_ değil_
none: hiçbir
keep: durakla duraklat filament_değiş renk_değiş destek desteğ brim kenar etek skirt raft sal_ ayar duvar dolulu dolgu katman yüzde hız_
asking: nasıl ne_kadar ne_zaman ne_ nedir neden niçin niye hangi kaç_ kim_ mıyım miyim muyum müyüm gerek_var gerekir mantıklı nerede acaba zaten dün_ geçen_sefer bilmiyorum belki unuttum sildim_ kaldırdım
asks: mı_ mi_ mu_ mü_
polite: misin mısın musun müsün misiniz mısınız musunuz müsünüz
colours: kırmızı mavi yeşil sarı siyah beyaz gri_ turuncu mor_ pembe kahverengi renk rengi
compare: karşılaştır hızlı fark tasarruf kıyasla
filament: boya / filament renk rengi bas_
profile: / profil ön_ayar malzeme işlem_profil
bed: / plaka tabla
plate: / plaka tabla
rotate: döndür çevir yatır eğ_ eğin / derece baş_aşağı ters_ düz_
scale: ölçekle büyüt küçült / büyük küçük yüksek boyut genişlik yüzde genişliğ yüksekliğ
move: taşı kaydır it_ hareket_ettir ilerlet geriye / sola sağa öne arkaya orta
copy: kopyala çoğalt klonla / kopya tane adet
mirror: aynala_ aynalay yansıt_ / aynalı
rename: yeniden_adlandır adlandır / adını_ ismini_
split: ayır_ ayırın_ ayırır_ böl_ bölün_ bölebilir_ parçala_
merge: birleştir_ birleştirin_ birleştirir_ birleştirebilir_ grupla_ gruplay kaynaştır_
text: kazı_ yaz_ yazın_ işle_
shape: delik_aç delik_del / delik deliğ küp blok silindir küre koni halka altıgen
orient: yönlendir / yönelim yön_ en_iyi_baskı en_uygun baskı_yönü iyi_konum
arrange: düzenle yerleştir diz_ dizin sırala hizala dağıt / düzgün düzenli
slice: dilimle slic
save: kaydet
export: dışa_aktar
pause: duraklat durdur dursun dur_ / durakla mola
swap: değiştir geç_ geçin geçir çevir / filament değişim rengi kırmızı
infill: dolgu infill dolulu
wall: duvar
support: destek desteğ destekl
layer: katman
brim: brim kenar
speed: hız yavaş
place: / ^sadece ^yalnızca ^hiç oluştur destek_olmasın desteksiz sadece_kanat engelle bloke
cut: kes_ kesin kesip kesebil keser_misin böl_ bölün bölebil böler_misin ikiye ayır_ testere ayır / yarı ikiye alt üst kesim kesit
side: sol_ solda sağ_ sağda arka ön_ önden taraf yan_ kenar)"},
{"ja", false, R"(general: して し てください にする 変更 変え 設定 使 選 上げ 下げ 増や 減ら 有効 無効 オン オフ 追加 開い 開く 開け 移動 適用 割り当て 切り替え 替え 付け 外し 置い 置く 入れ 印刷 切っ 持って なるように できる お願い
remove: 削除 消し 消す 消去 取り除 除去 取って 外し なくし
not: ないで ないよう なくて ~るな_ ~すな_ ~くな_ ~むな_
keep: 一時停止 ポーズ フィラメント交換 フィラメント変更 色替え サポート ブリム スカート ラフト 設定
asking: でしょうか べき どう どの どれ なぜ なんで 何 いつ どこ 誰 とは いくら 方がいい ほうがいい のかな かな 必要 もう削除 もう消 ました でした 昨日 前回 知りたい 忘れ かもしれ 気がする
asks: ですか ますか
polite: てくれ てもらえ ていただけ できますか てくれますか お願い できる
colours: 赤 青 緑 黄 黒 白 灰 グレー オレンジ 紫 ピンク 茶 色
compare: 比較 比べ 速い 早い 違い 節約 変わる
filament: 塗 / フィラメント 色 スロット
profile: / プロファイル プリセット 材料 素材 プロセス
bed: / プレート シート
plate: / プレート ベッド
rotate: 回転 回し 回す ひっくり返 裏返 傾け 倒し 寝かせ / 度 逆さ 向き 平ら
scale: 拡大 縮小 スケール 大きく 小さく / 大き 小さ 高さ サイズ 倍 幅
move: 移動 動か ずらし ずらす 寄せ 持ってい / 左 右 手前 奥 中央 真ん中
copy: コピー 複製 / 部 つ
mirror: 反転 ミラー 鏡像
rename: 名前を変 名前を付 名前をつけ リネーム 改名 / 名前
split: 分割 分離 分けて ばらして バラして
merge: 結合 統合 一つにまとめ 1つにまとめ ひとつにまとめ 合体 グループ化 くっつけ
text: 刻印 彫って 書いて
shape: 穴を開け 穴をあけ 穴あけ / 穴 立方体 ブロック 円柱 球 円錐 リング 六角 輪
orient: 自動方向 自動向き 方向を最適 向きを最適 向きを自動 / 方向 向き
arrange: 配置 並べ 整列 整理 レイアウト / きれい
slice: スライス
save: 保存
export: エクスポート 書き出
pause: 停止 止め / ポーズ 一時停止
swap: 交換 切り替え 替え 変え / フィラメント 色
infill: 充填 インフィル 密度 中身
wall: 壁 ウォール
support: サポート
layer: 積層 レイヤー 層
brim: ブリム
speed: 速度 速く 遅く スピード
place: / なし だけ のみ 不要 付けない つけない 入れない ブロック
cut: カット 切 分割 切断 真っ二つ / 半分 下 上
mm: ミリ
side: 左 右 前 後 側 横 端 奥 手前)"},
{"ko", false, R"(general: 해줘 해주 하세요 해 바꿔 바꾸 변경 설정 사용 선택 올려 올리 내려 낮춰 낮추 높여 높이고 늘려 줄여 켜 꺼 끄 활성화 비활성화 추가 열어 열기 적용 지정 맞춰 옮겨 이동 넣어 만들 써 놓아 놔 넘어가 비워 출력 넘겨
remove: 삭제 지워 지우 제거 없애 빼
not: 지_마 지마 지_말 지말 말아 말고
keep: 일시정지 일시_정지 필라멘트_교체 필라멘트_변경 색상_변경 서포트 지지대 브림 스커트 라프트 설정
asking: 어떻게 얼마 왜 언제 어디 누구 어느 어떤 무엇 뭐 뭔 몇 할까 될까 좋을까 해야 는지 무거워 되나 걸려 걸리 필요한 필요해 이미 어제 지난번 깜빡 같은데 같아 했어 했었 모르겠
asks: 까요 나요 인가
polite: 줄래 주실 줄_수 주시겠 주겠 부탁
colours: 빨간 빨강 파란 파랑 초록 녹색 노란 노랑 검은 검정 흰 하얀 회색 주황 보라 분홍 갈색 색
compare: 비교 빠르 빨라 빠른 차이 절약
filament: 칠해 색칠 / 필라멘트 색 슬롯
profile: / 프로파일 프로필 프리셋 재료 소재 공정
bed: / 플레이트 베드 판
plate: / 플레이트 베드 판
rotate: 회전 돌려 돌리 뒤집 기울 눕혀 눕히 틀어 / 거꾸로 방향 각도
scale: 확대 축소 키워 키우 스케일 줄여 / 크게 작게 높이 크기 배 너비
move: 이동 옮겨 옮기 움직 밀어 / 왼쪽 오른쪽 앞 뒤 가운데 중앙
copy: 복사 복제 / 사본 개 복사본
mirror: 대칭 미러 반전
rename: 이름을_바 이름_변경 이름을_변경 이름_바 이름을_지 / 이름
split: 분리 나눠 나누 쪼개 분할
merge: 합쳐 합치 병합 결합 묶어 그룹화 / 하나의_객체로
text: 새겨 써_ 써줘 적어 각인
shape: 뚫어 / 구멍 큐브 정육면체 블록 원기둥 구체 원뿔 링 고리 육각
orient: 자동_방향 방향을_자동 방향_최적 방향을_맞 방향을_최적 / 방향
arrange: 정렬 배치 배열 정리 / 깔끔
slice: 슬라이스 슬라이싱
save: 저장
export: 내보내
pause: 멈춰 멈추 정지 / 일시정지 일시_정지
swap: 교체 바꿔 바꾸 변경 전환 / 필라멘트 색
infill: 채우기 채움 인필 속을 밀도
wall: 벽
support: 서포트 지지대
layer: 레이어 층
brim: 브림
speed: 속도 빠르게 느리게
place: / 없이 만 넣지_마 빼 차단 막아
cut: 자르 잘라 절단 분할 나눠 나누 쪼개 분리 / 반으로 아래 위
mm: 밀리
side: 왼 오른 앞 뒤 옆 쪽)"},
{"zh_CN", false, R"(general: 设 改 换 用 选 调 提高 增加 降低 减少 减小 打开 关闭 开启 启用 禁用 关掉 添加 加 放 应用 切换 变 弄 做 把 给 移 去到 转到 新建 来 降 切到 打印 不要 换成 帮我 我要 我想要
remove: 删 移除 去掉 去除 清除 拿掉 拿走 砍掉
not: 勿 不准 不许 ~_别 请别 先别 千万别 别删 别动 别移 别切 别把 不要删 不要移 不要动 不要转 不要旋 不要切 不要缩 不要放 不要复 不要把 不要再 不要改 不要换 不要设 不要去
none: 不要 不用
keep: 暂停 换料 换色 更换 支撑 裙边 brim skirt 筏 设置
asking: 什么 怎么 怎样 如何 为什么 为何 多少 多久 多长 哪 几 是否 应该 要不要 需不需要 该不该 有没有 是不是 会不会 好不好 谁 呢 值得 感觉 好像 的话 什麼 怎麼 怎樣 為什麼 為何 多長 幾 應該 該不該 有沒有 會不會 誰 感覺 的話 已经 昨天 上次 刚才 我觉得 总觉得 不知道 可能 忘了 已經 剛才 我覺得 總覺得 比较好 比較好
asks: 吗 嗎
polite: 能不能帮 可以帮 能帮 能不能把 可以把 能把 可不可以 麻烦 请 帮我 可以给 可以吗$ 行吗$ 好吗$ _可以 _能 可以再 可以改 可以变
colours: 红 蓝 绿 黄 黑 白 灰 橙 紫 粉 棕 色
compare: 比较 对比 更快 比一比 差别 区别 省料 哪个 差多少
filament: 涂 / 耗材 料 色 丝
profile: / 配置 预设 材料 工艺 PETG_
bed: / 打印板 板 热床 工程
plate: / 盘 打印板 板
rotate: 旋转 转 翻转 翻 倾斜 倒 平放 躺 顺时针 逆时针 放平 / 度 倒过来
scale: 缩放 放大 缩小 弄小 弄大 小一点 大一点 / 大 小 高 尺寸 倍 宽
move: 移动 移到 挪 平移 移 靠 / 左 右 前 后 中间 中央
copy: 复制 克隆 拷贝 加够 / 副本 份 一样 同样 个副本
mirror: 镜像 翻转成镜
rename: 重命名 改名 命名 / 名字 名称
split: 拆分 分离 拆成 拆开 分割 / 成单独的对象$
merge: 合并 组合起来 组合成 组合在一起 合成一 拼合 编组 / 成一个对象$
text: 刻上 刻字 写上 雕刻
shape: 钻孔 打孔 钻一个 打一个 / 孔 洞 立方体 方块 圆柱 球 圆锥 圆环 六角 吊环
orient: 自动朝向 朝向 定向 摆正 换个朝向 / 朝向 方向 最适合打印
arrange: 排列 摆放 布局 整理 排 摆 自动摆 / 整齐
slice: 切片 切一 切当前 再切
save: 保存
export: 导出
pause: 停 / 暂停
swap: 换 切换 改 / 耗材 色 料 换料
infill: 填充 里面
wall: 墙 壁
support: 支撑
layer: 层
brim: 裙边 brim
speed: 速度 快 慢
place: / 不要 不加 只 仅 别 屏蔽 阻止 禁止
cut: 切 剪 分割 锯 分成 分开 对半切 / 两半 一半 底部 顶部
mm: 毫米
side: 左 右 前 后 侧 边)"},
{"zh_TW", false, R"(general: 設 改 換 用 選 調 提高 增加 降低 減少 減小 打開 關閉 開啟 啟用 停用 關掉 新增 加 放 套用 切換 變 弄 做 把 將 給 移 轉到 來 降 切到 列印 印 不要 換成 縮 幫我 我要 我想要
remove: 刪 移除 去掉 去除 清除 拿掉 拿走 砍掉
not: 勿 不准 不許 ~_別 請別 先別 千萬別 別刪 別動 別移 別切 別把 不要刪 不要移 不要動 不要轉 不要旋 不要切 不要縮 不要放 不要複 不要把 不要再 不要改 不要換 不要設 不要去
none: 不要 不用
keep: 暫停 換料 換色 更換 支撐 裙邊 brim skirt 筏 設定
asking: 什麼 怎麼 怎樣 如何 為什麼 為何 多少 多久 多長 哪 幾 是否 應該 要不要 需不需要 該不該 有沒有 是不是 會不會 好不好 誰 呢 值得 感覺 好像 的話 什么 怎么 怎样 为什么 为何 多长 几 应该 该不该 有没有 会不会 谁 感觉 的话 已經 昨天 上次 剛才 我覺得 總覺得 不知道 可能 忘了 已经 刚才 我觉得 总觉得 比較好 比较好
asks: 嗎 吗
polite: 能不能幫 可以幫 能幫 能不能把 可以把 能把 可不可以 麻煩 請 幫我 可以給 可以將 可以嗎$ 行嗎$ 好嗎$ _可以 _能 可以再 可以改 可以變
colours: 紅 藍 綠 黃 黑 白 灰 橙 橘 紫 粉 棕 色
compare: 比較 對比 更快 比一比 差別 差異 省料 哪個 差多少 差幾 對照
filament: 塗 / 線材 耗材 料 色 絲
profile: / 設定檔 預設 材料 工藝 製程
bed: / 列印板 板 熱床 工程
plate: / 盤 列印板 板
rotate: 旋轉 轉 翻轉 翻 傾斜 倒 平放 躺 順時針 逆時針 躺平 放平 / 度 倒過來
scale: 縮放 放大 縮小 縮成 弄小 弄大 小一點 大一點 / 大 小 高 尺寸 倍 寬
move: 移動 移到 挪 平移 移 靠 / 左 右 前 後 中間 中央
copy: 複製 克隆 拷貝 加夠 / 副本 複本 份 一樣 同樣 總共
mirror: 鏡像 鏡射
rename: 重新命名 改名 命名 / 名字 名稱
split: 拆分 分離 拆成 拆開 分割 / 成單獨的物件$
merge: 合併 組合起來 組合成 組合在一起 合成一 拼合 組成群組 / 成一個物件$
text: 刻上 刻字 寫上 雕刻
shape: 鑽孔 打孔 鑽一個 打一個 / 孔 洞 立方體 方塊 圓柱 球 圓錐 圓環 六角 吊環
orient: 自動定向 自動朝向 朝向 定向 擺正 擺法 / 朝向 方向
arrange: 排列 擺放 佈局 整理 排 擺 / 整齊
slice: 切片 切一 切目前 再切
save: 儲存 保存
export: 匯出 導出
pause: 停 / 暫停
swap: 換 切換 改 / 線材 耗材 色 料 換料
infill: 填充 裡面
wall: 牆 壁
support: 支撐
layer: 層
brim: 裙邊 brim
speed: 速度 快 慢
place: / 不要 不加 只 僅 別 屏蔽 阻擋 禁止 封鎖
cut: 切 剪 分割 鋸 分成 分開 對半切 / 兩半 一半 底部 頂部
mm: 毫米 公釐
side: 左 右 前 後 側 邊)"},
{"th", false, R"(general: ตั้ง ปรับ เปลี่ยน ทำ ใช้ เลือก เพิ่ม ลด เปิด ปิด ใส่ ให้ ย้าย วาง ไปที่ สลับ กำหนด สร้าง เอา ขอ พิมพ์
remove: ลบ เอาออก นำออก ถอด ตัดออก
not: อย่า ห้าม
none: ไม่ต้อง
keep: หยุด การเปลี่ยน ซัพพอร์ต ตัวรองรับ ส่วนรองรับ ขอบยึด brim skirt raft การตั้งค่า หยุดชั่วคราว จุดหยุด
asking: อย่างไร ยังไง ทำไม เท่าไหร่ เท่าไร กี่ เมื่อไหร่ ที่ไหน ใคร อะไร คืออะไร ควร จำเป็น นานแค่ไหน แค่ไหน อันไหน แบบไหน น่าจะ กลางแจ้ง แล้วครับ แล้วค่ะ ไปแล้ว เมื่อวาน คราวก่อน ครั้งก่อน ลืม เผลอ ไม่แน่ใจ ไม่รู้ อาจจะ ถ้า ตรงไหน ถูกแบ่ง ถูกตัด
asks: ไหม มั้ย หรือเปล่า หรือไม่
polite: ช่วย ได้ไหม ได้มั้ย ได้หรือเปล่า รบกวน หน่อย
colours: แดง น้ำเงิน ฟ้า เขียว เหลือง ดำ ขาว เทา ส้ม ม่วง ชมพู น้ำตาล สี
compare: เปรียบเทียบ เทียบ เร็วกว่า ต่างกัน ประหยัด
filament: ระบาย ทาสี / เส้น ฟิลาเมนต์ ฟิลาเมนท์ สี
profile: / โปรไฟล์ พรีเซ็ต วัสดุ process
bed: / เพลท แผ่น ฐานพิมพ์ เพลต
plate: / เพลท เพลต แผ่น ฐานพิมพ์ ถาด
rotate: หมุน พลิก คว่ำ เอียง ตะแคง นอนราบ / องศา กลับหัว
scale: ขยาย ย่อ ปรับขนาด สเกล / ใหญ่ เล็ก สูง ขนาด กว้าง เปอร์เซ็นต์
move: เลื่อน ย้าย ขยับ / ซ้าย ขวา หน้า หลัง กลาง
copy: คัดลอก ทำสำเนา ก๊อป ก็อป โคลน ทำซ้ำ / สำเนา ชุด แบบเดียวกัน เหมือนเดิม เพิ่มอีก
mirror: มิเรอร์ สะท้อน พลิกกระจก แบบกระจก
rename: เปลี่ยนชื่อ ตั้งชื่อ
split: แยกโมเดล แยกวัตถุ แยกชิ้น แยกเป็น แยกออก แยกตัว แบ่ง
merge: เข้าด้วยกัน รวมวัตถุ รวมชิ้น รวมโมเดล รวมทุก รวมเป็น ผสาน จัดกลุ่ม
text: สลัก เขียน
shape: เจาะ / รูขนาด รูตรง รูที่ ลูกบาศก์ บล็อก ทรงกระบอก ทรงกลม กรวย วงแหวน หกเหลี่ยม ห่วง
orient: จัดทิศ ปรับทิศ จัดวางทิศ วางแนว ปรับแนว จัดแนว หันโมเดล / ทิศทาง การวางแนว พิมพ์ได้ดีที่สุด
arrange: จัดเรียง จัดวาง เรียง จัดระเบียบ จัด / เรียบร้อย ระเบียบ
slice: สไลซ์ สไลด์ ตัดแบ่ง slice สไลส์
save: บันทึกโปรเจกต์ บันทึกโปรเจค บันทึกไฟล์ บันทึกงาน
export: ส่งออก
pause: หยุด พัก / หยุดชั่วคราว
swap: เปลี่ยน สลับ / เส้น ฟิลาเมนต์ สี เลเยอร์สุดท้าย
infill: infill ไส้ใน เติม อินฟิล ความหนาแน่น
wall: ผนัง
support: ซัพพอร์ต รองรับ support
layer: ชั้น เลเยอร์
brim: brim ขอบยึด
speed: ความเร็ว เร็ว ช้า
place: / ไม่ต้อง ไม่เอา เฉพาะ อย่าใส่ ไม่ใส่ บล็อก กัน
cut: ตัด ผ่า แบ่ง เลื่อย หั่น แยก / ครึ่ง
mm: มม มิลลิเมตร
side: ซ้าย ขวา หน้า หลัง ด้าน ส่วนบน ส่วนล่าง ก้น ยอด)"},
{"vi", true, R"(general: đặt_ đổi_ thay_ chỉnh_ điều_chỉnh dùng_ sử_dụng chọn_ tăng_ giảm_ hạ_ nâng_ bật_ tắt_ thêm_ cho_ mở_ chuyển_ áp_dụng làm_ gán_ để_ tạo_ thiết_lập cài_ đưa_ sửa_ in_ qua_ muốn_ chèn_ tải_ giùm_
remove: xóa_ xoá_ gỡ_ loại_bỏ bỏ_
not: đừng_ chớ_ ^không_ không_được_ không_xóa_ không_xoá_ không_gỡ_ không_bỏ_ không_di_ không_dịch_ không_xoay_ không_cắt_ không_tách_ không_đổi_ không_thay_ không_phóng_ không_làm_ không_sao_ không_slice_ không_in_
none: không_cần_
keep: tạm_dừng điểm_dừng thay_filament đổi_màu thay_nhựa hỗ_trợ support giá_đỡ brim viền_ skirt raft cài_đặt
asking: có_nên bao_nhiêu bao_lâu tại_sao vì_sao thế_nào như_thế_nào làm_sao khi_nào ở_đâu ai_ gì_ nào_ là_gì cần_phải có_cần tôi_có hay_không mấy_ ^có_ đáng_ sao_lại sao_nó xong_rồi_thì chắc_sẽ đã_ hôm_qua lần_trước quên_ lỡ_ mình_thấy tôi_thấy không_biết có_lẽ
polite: bạn_có_thể giúp_ hãy_ giùm_ hộ_ làm_ơn được_không
colours: đỏ_ xanh_ vàng_ đen_ trắng_ xám_ cam_ tím_ hồng_ nâu_ màu_
compare: so_sánh nhanh_hơn khác_nhau tiết_kiệm chênh
filament: tô_ sơn_ / filament màu_ nhựa_ sợi_
profile: / profile hồ_sơ cấu_hình vật_liệu process preset
bed: / đĩa_ tấm_ bàn_in khay_ mặt_bàn bàn_
plate: / đĩa_ tấm_ khay_ bàn_in bàn_
rotate: xoay_ quay_ lật_ nghiêng_ nằm_phẳng úp_ / độ_ ngược_
scale: phóng_to thu_nhỏ phóng_ tỉ_lệ tỷ_lệ co_giãn / lớn_ nhỏ_ to_ cao_ kích_thước rộng_ chiều_rộng chiều_cao
move: di_chuyển dịch_ dời_ đẩy_ chuyển_ nhích_ / trái_ phải_ trước_ sau_ giữa_
copy: sao_chép nhân_bản nhân_đôi copy_ / bản_sao bản_ giống_vậy cái_giống
mirror: lật_gương phản_chiếu đối_xứng
rename: đổi_tên đặt_tên đặt_lại_tên gọi_là / tên_
split: tách_ chia_cụm chia_mô chia_vật chia_thành phân_tách / vật_thể_riêng_biệt$
merge: gộp_ ghép_hai ghép_các ghép_tay ghép_tất ghép_chúng hợp_nhất kết_hợp ^nhóm_ nhóm_tất_cả nhóm_các nối_hai nối_các / một_vật_thể$
text: khắc_ viết_
shape: khoan_ đục_ / lỗ_ khối_ hình_lập_phương hình_trụ hình_cầu hình_nón vòng_ lục_giác móc_
orient: định_hướng tự_định_hướng xoay_hướng về_hướng / hướng_ dễ_in
arrange: sắp_xếp xếp_ bố_trí dàn_ / gọn_ ngay_ngắn
slice: slice cắt_lớp cắt_lát
save: lưu_lại lưu_dự_án lưu_tệp lưu_file lưu_project
export: xuất_ra xuất_file xuất_tệp xuất_mô_hình xuất_dự_án
pause: tạm_dừng dừng_ / tạm_dừng điểm_dừng
swap: đổi_ thay_ chuyển_ / filament màu_ nhựa_
infill: infill điền_đầy lấp_đầy độ_đầy độ_đặc
wall: tường_ thành_ vách_
support: hỗ_trợ support giá_đỡ chống_đỡ
layer: lớp_
brim: brim viền_
speed: tốc_độ nhanh_ chậm_
asks: không$
place: / ^không ^chỉ tạo không_cần_support không_support chặn
cut: cắt chia_đôi chia_mô cưa_ tách bổ_đôi xẻ chia_dọc chia_ngang chia_thành / đôi nửa đáy đỉnh
side: trái phải trước sau_ bên cạnh)"},
{"id", true, R"(general: atur ubah ganti pakai gunakan pilih naikkan turunkan tambah kurangi aktifkan nonaktifkan matikan nyalakan hidupkan buat_ buka beri kasih terapkan pindah taruh letakkan jadikan setel set_ tingkatkan perbesar tolong bikin dibikin cetak_ sesuaikan sisipkan posisikan masukkan muat_ aku_mau saya_mau
remove: hapus buang hilangkan singkirkan
not: jangan tidak_ bukan_ nggak_ gak_
keep: jeda pause penggantian pergantian penyangga support penopang brim pinggiran skirt raft pengaturan
asking: apa_ berapa kenapa mengapa bagaimana gimana kapan_ dimana di_mana siapa mana_ haruskah perlukah sebaiknya_saya perlu_saya harus_saya apa_itu cara_ perlu_nggak perlu_tidak perlu_gak masih_bisa sudah_ kemarin terakhir_kali biasanya menurutku lupa_ mungkin tadi_ rasanya
asks: apakah
polite: bisakah bisa_kamu bisa_tolong tolong bisa_anda bisa_ dapatkah bisakah_kamu
colours: merah biru hijau kuning hitam putih abu oranye jingga ungu pink merah_muda cokelat coklat warna
compare: banding lebih_cepat beda hemat selisih
filament: warnai cat_ / filamen warna
profile: / profil preset bahan material proses
bed: / pelat plat_ plate alas
plate: / pelat plat_ plate alas
rotate: putar rotasi balik miringkan rebahkan dibalik diputar / derajat terbalik
scale: skala perbesar perkecil besarkan kecilkan dibesarkan dikecilkan / besar kecil tinggi ukuran lebar persen ukurannya lebarnya
move: geser pindah gerakkan mundurkan majukan digeser / kiri kanan depan belakang tengah
copy: salin gandakan duplikat kopi copy kloning perbanyak / salinan kopi duplikat sama_persis lagi_yang
mirror: cerminkan mencerminkan / jadi_cermin
rename: ganti_nama ubah_nama namai namakan beri_nama / nama_
split: pisahkan_ memisahkan_ ^pecah_ pecahkan_ bagi_menjadi uraikan_ / objek_terpisah$
merge: gabungkan_ menggabungkan_ satukan_ menyatukan_ kelompokkan_ rakit_ / satu_objek$
text: ukir tulis grafir
shape: bor_ lubangi / lubang kubus balok silinder bola_ kerucut cincin segi_enam
orient: orientasikan arahkan / orientasi arah_yang arah_cetak
arrange: susun tata_ atur_semua rapikan atur_ulang atur_otomatis / rapi posisinya
slice: slice potong iris_
save: simpan
export: ekspor
pause: jeda berhenti pause hentikan / jeda
swap: ganti tukar beralih / filamen warna penggantian
infill: isian infill pengisi
wall: dinding
support: penyangga support penopang
layer: lapisan layer
brim: brim pinggiran
speed: kecepatan cepat lambat
place: / ^tanpa ^jangan ^hanya ^cuma buat hasilkan tanpa_support tanpa_penyangga hanya_di blokir halangi cegah
cut: potong belah bagi_ bagikan pisah gergaji iris_ / dua setengah bawah atas potongan
side: kiri kanan depan belakang sisi samping)"}};
    return words;
}

}} // namespace Slic3r::GUI
