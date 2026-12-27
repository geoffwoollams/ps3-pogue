#include "stdafx.h"
#include "words.h"

#include "Emu/localized_string_id.h"

#include <pogue_overlay.h>

#include <algorithm>
#include <array>
#include <cstdlib>

namespace
{
	enum word
	{
		yes, no, ok, back, save, bronze, silver, gold, platinum, new_save, choose_new, no_saves, delete_a_save, load_a_save,
		ask_save, ask_load, ask_delete, ask_replace, deleted, saving, loading, save_damaged, save_failed, no_room, needed,
		goes_on, ends, delete_data, data_missing, data_damaged, folder, error, an_error, crashed, keyboard, type_text,
		type_password, count
	};

	struct Words
	{
		const char* language;
		const char* wait;
		// Empty where the fonts of the console's windows, which draw one letter after another, can't show it
		std::array<const char*, count> windows;
	};

	const Words s_words[] = {
		{"en", "Getting the game ready. The first time takes a few minutes.", {
			"Yes", "No", "OK", "Back", "Save",
			"You have earned a bronze trophy.", "You have earned a silver trophy.", "You have earned a gold trophy.", "You have earned a platinum trophy.", "New save",
			"Choose this to make a new save.", "There is no saved data.", "Delete a save", "Load a save", "Save this data?",
			"Load this data?", "Delete this data?", "Replace this data?", "The data was deleted.", "Saving…",
			"Loading…", "The saved data is damaged.", "Couldn't save or load.", "There isn't enough room on the disk.", "Needed: %0 KB",
			"The game goes on.", "The game ends.", "Delete the game's data, then start the game again.", "The game's data wasn't found.", "The game's data is damaged.",
			"Folder: %0", "Error: %0", "An error has occurred.", "The game has probably crashed. You can quit it.", "On-screen keyboard",
			"Type the text", "Type the password"}},
		{"mi", "E whakarite ana i te kēmu. He meneti torutoru te roa i te wā tuatahi.", {
			"Āe", "Kāo", "OK", "Hoki", "Tiaki",
			"Kua riro i a koe he tohutoa parāhi.", "Kua riro i a koe he tohutoa hiriwa.", "Kua riro i a koe he tohutoa kōura.", "Kua riro i a koe he tohutoa paratinamu.", "Tiakinga hou",
			"Kōwhiria tēnei hei hanga i tētahi tiakinga hou.", "Kāore he raraunga kua tiakina.", "Mukua tētahi tiakinga", "Utaina tētahi tiakinga", "Me tiaki ēnei raraunga?",
			"Me uta ēnei raraunga?", "Me muku ēnei raraunga?", "Me whakakapi ēnei raraunga?", "Kua mukua ngā raraunga.", "E tiaki ana…",
			"E uta mai ana…", "Kua pakaru ngā raraunga kua tiakina.", "Kāore i taea te tiaki, te uta rānei.", "Kāore i te rawaka te wāhi wātea i te kōpae.", "E hiahiatia ana: %0 KB",
			"Ka haere tonu te kēmu.", "Ka mutu te kēmu.", "Mukua ngā raraunga o te kēmu, kātahi ka tīmata anō i te kēmu.", "Kāore i kitea ngā raraunga o te kēmu.", "Kua pakaru ngā raraunga o te kēmu.",
			"Kōpaki: %0", "Hapa: %0", "Kua puta he hapa.", "Kua hinga pea te kēmu. Ka taea e koe te puta.", "Papapātuhi ā-mata",
			"Patopatohia te kuputuhi", "Patopatohia te kupuhipa"}},
		{"zh-CN", "正在准备游戏。首次需要几分钟。", {
			"是", "否", "确定", "返回", "保存",
			"你获得了一个铜奖杯。", "你获得了一个银奖杯。", "你获得了一个金奖杯。", "你获得了一个白金奖杯。", "新存档",
			"选择此项可新建存档。", "没有已保存的数据。", "删除存档", "读取存档", "要保存此数据吗？",
			"要读取此数据吗？", "要删除此数据吗？", "要覆盖此数据吗？", "数据已删除。", "正在保存…",
			"正在读取…", "保存的数据已损坏。", "无法保存或读取。", "磁盘空间不足。", "需要：%0 KB",
			"游戏将继续。", "游戏将结束。", "请删除游戏数据，然后重新启动游戏。", "找不到游戏数据。", "游戏数据已损坏。",
			"文件夹：%0", "错误：%0", "发生错误。", "游戏可能已崩溃。你可以退出游戏。", "屏幕键盘",
			"输入文字", "输入密码"}},
		{"zh-TW", "正在準備遊戲。第一次需要幾分鐘。", {
			"是", "否", "確定", "返回", "儲存",
			"您獲得了一座銅獎盃。", "您獲得了一座銀獎盃。", "您獲得了一座金獎盃。", "您獲得了一座白金獎盃。", "新存檔",
			"選擇此項可建立新存檔。", "沒有已儲存的資料。", "刪除存檔", "載入存檔", "要儲存此資料嗎？",
			"要載入此資料嗎？", "要刪除此資料嗎？", "要覆寫此資料嗎？", "資料已刪除。", "正在儲存…",
			"正在載入…", "儲存的資料已損壞。", "無法儲存或載入。", "磁碟空間不足。", "需要：%0 KB",
			"遊戲將繼續。", "遊戲將結束。", "請刪除遊戲資料，然後重新啟動遊戲。", "找不到遊戲資料。", "遊戲資料已損壞。",
			"資料夾：%0", "錯誤：%0", "發生錯誤。", "遊戲可能已當機。您可以結束遊戲。", "螢幕鍵盤",
			"輸入文字", "輸入密碼"}},
		{"fr", "Préparation du jeu. La première fois, cela prend quelques minutes.", {
			"Oui", "Non", "OK", "Retour", "Enregistrer",
			"Vous avez obtenu un trophée de bronze.", "Vous avez obtenu un trophée d'argent.", "Vous avez obtenu un trophée d'or.", "Vous avez obtenu un trophée de platine.", "Nouvelle sauvegarde",
			"Choisissez ceci pour créer une nouvelle sauvegarde.", "Il n'y a pas de données sauvegardées.", "Supprimer une sauvegarde", "Charger une sauvegarde", "Sauvegarder ces données ?",
			"Charger ces données ?", "Supprimer ces données ?", "Remplacer ces données ?", "Les données ont été supprimées.", "Sauvegarde…",
			"Chargement…", "Les données sauvegardées sont endommagées.", "Impossible de sauvegarder ou de charger.", "Il n'y a pas assez de place sur le disque.", "Nécessaire : %0 Ko",
			"Le jeu continue.", "Le jeu s'arrête.", "Supprimez les données du jeu, puis relancez-le.", "Les données du jeu sont introuvables.", "Les données du jeu sont endommagées.",
			"Dossier : %0", "Erreur : %0", "Une erreur s'est produite.", "Le jeu a probablement planté. Vous pouvez le quitter.", "Clavier à l'écran",
			"Saisissez le texte", "Saisissez le mot de passe"}},
		{"ru", "Подготовка игры. В первый раз это занимает несколько минут.", {
			"Да", "Нет", "OK", "Назад", "Сохранить",
			"Вы получили бронзовый трофей.", "Вы получили серебряный трофей.", "Вы получили золотой трофей.", "Вы получили платиновый трофей.", "Новое сохранение",
			"Выберите, чтобы создать новое сохранение.", "Сохранённых данных нет.", "Удалить сохранение", "Загрузить сохранение", "Сохранить эти данные?",
			"Загрузить эти данные?", "Удалить эти данные?", "Заменить эти данные?", "Данные удалены.", "Сохранение…",
			"Загрузка…", "Сохранённые данные повреждены.", "Не удалось сохранить или загрузить.", "На диске недостаточно места.", "Требуется: %0 КБ",
			"Игра продолжится.", "Игра завершится.", "Удалите данные игры и запустите её снова.", "Данные игры не найдены.", "Данные игры повреждены.",
			"Папка: %0", "Ошибка: %0", "Произошла ошибка.", "Вероятно, в игре произошёл сбой. Из неё можно выйти.", "Экранная клавиатура",
			"Введите текст", "Введите пароль"}},
		{"es", "Preparando el juego. La primera vez tarda unos minutos.", {
			"Sí", "No", "OK", "Atrás", "Guardar",
			"Ganaste un trofeo de bronce.", "Ganaste un trofeo de plata.", "Ganaste un trofeo de oro.", "Ganaste un trofeo de platino.", "Partida guardada nueva",
			"Elige esto para crear una partida guardada nueva.", "No hay datos guardados.", "Eliminar una partida guardada", "Cargar una partida guardada", "¿Guardar estos datos?",
			"¿Cargar estos datos?", "¿Eliminar estos datos?", "¿Reemplazar estos datos?", "Se eliminaron los datos.", "Guardando…",
			"Cargando…", "Los datos guardados están dañados.", "No se pudo guardar o cargar.", "No hay espacio suficiente en el disco.", "Se necesitan: %0 KB",
			"El juego continúa.", "El juego se cierra.", "Elimina los datos del juego y vuelve a iniciarlo.", "No se encontraron los datos del juego.", "Los datos del juego están dañados.",
			"Carpeta: %0", "Error: %0", "Se produjo un error.", "Es probable que el juego haya fallado. Puedes salir de él.", "Teclado en pantalla",
			"Escribe el texto", "Escribe la contraseña"}},
		{"pt-BR", "Preparando o jogo. A primeira vez leva alguns minutos.", {
			"Sim", "Não", "OK", "Voltar", "Salvar",
			"Você ganhou um troféu de bronze.", "Você ganhou um troféu de prata.", "Você ganhou um troféu de ouro.", "Você ganhou um troféu de platina.", "Novo jogo salvo",
			"Escolha isto para criar um novo jogo salvo.", "Não há dados salvos.", "Excluir um jogo salvo", "Carregar um jogo salvo", "Salvar estes dados?",
			"Carregar estes dados?", "Excluir estes dados?", "Substituir estes dados?", "Os dados foram excluídos.", "Salvando…",
			"Carregando…", "Os dados salvos estão danificados.", "Não foi possível salvar ou carregar.", "Não há espaço suficiente no disco.", "Necessário: %0 KB",
			"O jogo continua.", "O jogo será encerrado.", "Exclua os dados do jogo e inicie-o de novo.", "Os dados do jogo não foram encontrados.", "Os dados do jogo estão danificados.",
			"Pasta: %0", "Erro: %0", "Ocorreu um erro.", "Provavelmente ocorreu uma falha no jogo. Você pode sair dele.", "Teclado virtual",
			"Digite o texto", "Digite a senha"}},
		{"de", "Das Spiel wird vorbereitet. Beim ersten Mal dauert das ein paar Minuten.", {
			"Ja", "Nein", "OK", "Zurück", "Speichern",
			"Sie haben eine Bronze-Trophäe erhalten.", "Sie haben eine Silber-Trophäe erhalten.", "Sie haben eine Gold-Trophäe erhalten.", "Sie haben eine Platin-Trophäe erhalten.", "Neuer Spielstand",
			"Wählen Sie dies, um einen neuen Spielstand anzulegen.", "Es sind keine gespeicherten Daten vorhanden.", "Spielstand löschen", "Spielstand laden", "Diese Daten speichern?",
			"Diese Daten laden?", "Diese Daten löschen?", "Diese Daten ersetzen?", "Die Daten wurden gelöscht.", "Wird gespeichert …",
			"Wird geladen …", "Die gespeicherten Daten sind beschädigt.", "Speichern oder Laden fehlgeschlagen.", "Auf der Festplatte ist nicht genug Platz.", "Benötigt: %0 KB",
			"Das Spiel läuft weiter.", "Das Spiel wird beendet.", "Löschen Sie die Daten des Spiels und starten Sie es neu.", "Die Daten des Spiels wurden nicht gefunden.", "Die Daten des Spiels sind beschädigt.",
			"Ordner: %0", "Fehler: %0", "Ein Fehler ist aufgetreten.", "Das Spiel ist wahrscheinlich abgestürzt. Sie können es beenden.", "Bildschirmtastatur",
			"Text eingeben", "Passwort eingeben"}},
		{"ja", "ゲームの準備をしています。初回は数分かかります。", {
			"はい", "いいえ", "OK", "戻る", "保存",
			"ブロンズトロフィーを獲得しました。", "シルバートロフィーを獲得しました。", "ゴールドトロフィーを獲得しました。", "プラチナトロフィーを獲得しました。", "新しいセーブデータ",
			"新しいセーブデータを作成するには、これを選んでください。", "セーブデータがありません。", "セーブデータを削除", "セーブデータを読み込む", "このデータをセーブしますか？",
			"このデータを読み込みますか？", "このデータを削除しますか？", "このデータを上書きしますか？", "データを削除しました。", "セーブしています…",
			"読み込んでいます…", "セーブデータが破損しています。", "セーブまたは読み込みができませんでした。", "ディスクの空き容量が足りません。", "必要な容量：%0 KB",
			"ゲームは続行します。", "ゲームは終了します。", "ゲームのデータを削除してから、ゲームをもう一度起動してください。", "ゲームのデータが見つかりませんでした。", "ゲームのデータが破損しています。",
			"フォルダー：%0", "エラー：%0", "エラーが発生しました。", "ゲームがクラッシュした可能性があります。終了できます。", "スクリーンキーボード",
			"文字を入力", "パスワードを入力"}},
		{"ko", "게임을 준비하는 중입니다. 처음에는 몇 분이 걸립니다.", {
			"예", "아니요", "확인", "뒤로", "저장",
			"브론즈 트로피를 획득했습니다.", "실버 트로피를 획득했습니다.", "골드 트로피를 획득했습니다.", "플래티넘 트로피를 획득했습니다.", "새 저장 데이터",
			"새 저장 데이터를 만들려면 선택하세요.", "저장 데이터가 없습니다.", "저장 데이터 삭제", "저장 데이터 불러오기", "이 데이터를 저장할까요?",
			"이 데이터를 불러올까요?", "이 데이터를 삭제할까요?", "이 데이터를 덮어쓸까요?", "데이터를 삭제했습니다.", "저장 중…",
			"불러오는 중…", "저장 데이터가 손상되었습니다.", "저장하거나 불러오지 못했습니다.", "디스크 공간이 부족합니다.", "필요한 공간: %0KB",
			"게임을 계속합니다.", "게임을 종료합니다.", "게임 데이터를 삭제한 다음 게임을 다시 시작하세요.", "게임 데이터를 찾지 못했습니다.", "게임 데이터가 손상되었습니다.",
			"폴더: %0", "오류: %0", "오류가 발생했습니다.", "게임이 충돌한 것 같습니다. 종료해도 됩니다.", "화면 키보드",
			"텍스트 입력", "비밀번호 입력"}},
		{"it", "Preparazione del gioco. La prima volta richiede qualche minuto.", {
			"Sì", "No", "OK", "Indietro", "Salva",
			"Hai ottenuto un trofeo di bronzo.", "Hai ottenuto un trofeo d'argento.", "Hai ottenuto un trofeo d'oro.", "Hai ottenuto un trofeo di platino.", "Nuovo salvataggio",
			"Scegli questa voce per creare un nuovo salvataggio.", "Non ci sono dati salvati.", "Elimina un salvataggio", "Carica un salvataggio", "Salvare questi dati?",
			"Caricare questi dati?", "Eliminare questi dati?", "Sostituire questi dati?", "I dati sono stati eliminati.", "Salvataggio in corso…",
			"Caricamento in corso…", "I dati salvati sono danneggiati.", "Impossibile salvare o caricare.", "Non c'è abbastanza spazio sul disco.", "Necessari: %0 KB",
			"Il gioco continua.", "Il gioco si chiude.", "Elimina i dati del gioco, poi riavvialo.", "I dati del gioco non sono stati trovati.", "I dati del gioco sono danneggiati.",
			"Cartella: %0", "Errore: %0", "Si è verificato un errore.", "Il gioco si è probabilmente arrestato in modo anomalo. Puoi uscire.", "Tastiera su schermo",
			"Scrivi il testo", "Scrivi la password"}},
		{"pl", "Przygotowywanie gry. Za pierwszym razem trwa to kilka minut.", {
			"Tak", "Nie", "OK", "Wstecz", "Zapisz",
			"Zdobywasz brązowe trofeum.", "Zdobywasz srebrne trofeum.", "Zdobywasz złote trofeum.", "Zdobywasz platynowe trofeum.", "Nowy zapis",
			"Wybierz, aby utworzyć nowy zapis.", "Brak zapisanych danych.", "Usuń zapis", "Wczytaj zapis", "Zapisać te dane?",
			"Wczytać te dane?", "Usunąć te dane?", "Zastąpić te dane?", "Dane zostały usunięte.", "Zapisywanie…",
			"Wczytywanie…", "Zapisane dane są uszkodzone.", "Nie udało się zapisać lub wczytać.", "Na dysku jest za mało miejsca.", "Potrzeba: %0 KB",
			"Gra będzie kontynuowana.", "Gra zostanie zakończona.", "Usuń dane gry, a potem uruchom ją ponownie.", "Nie znaleziono danych gry.", "Dane gry są uszkodzone.",
			"Folder: %0", "Błąd: %0", "Wystąpił błąd.", "Gra prawdopodobnie uległa awarii. Możesz ją zakończyć.", "Klawiatura ekranowa",
			"Wpisz tekst", "Wpisz hasło"}},
		{"uk", "Готуємо гру. Першого разу це триває кілька хвилин.", {
			"Так", "Ні", "OK", "Назад", "Зберегти",
			"Ви отримали бронзовий трофей.", "Ви отримали срібний трофей.", "Ви отримали золотий трофей.", "Ви отримали платиновий трофей.", "Нове збереження",
			"Виберіть, щоб створити нове збереження.", "Збережених даних немає.", "Видалити збереження", "Завантажити збереження", "Зберегти ці дані?",
			"Завантажити ці дані?", "Видалити ці дані?", "Замінити ці дані?", "Дані видалено.", "Збереження…",
			"Завантаження…", "Збережені дані пошкоджено.", "Не вдалося зберегти або завантажити.", "На диску недостатньо місця.", "Потрібно: %0 КБ",
			"Гра триватиме.", "Гра завершиться.", "Видаліть дані гри, а потім запустіть її знову.", "Дані гри не знайдено.", "Дані гри пошкоджено.",
			"Тека: %0", "Помилка: %0", "Сталася помилка.", "Імовірно, у грі стався збій. З неї можна вийти.", "Екранна клавіатура",
			"Введіть текст", "Введіть пароль"}},
		{"tr", "Oyun hazırlanıyor. İlk seferi birkaç dakika sürer.", {
			"Evet", "Hayır", "Tamam", "Geri", "Kaydet",
			"Bronz kupa kazandınız.", "Gümüş kupa kazandınız.", "Altın kupa kazandınız.", "Platin kupa kazandınız.", "Yeni kayıt",
			"Yeni bir kayıt oluşturmak için bunu seçin.", "Kayıtlı veri yok.", "Kayıt sil", "Kayıt yükle", "Bu veriler kaydedilsin mi?",
			"Bu veriler yüklensin mi?", "Bu veriler silinsin mi?", "Bu verilerin yerine yenisi yazılsın mı?", "Veriler silindi.", "Kaydediliyor…",
			"Yükleniyor…", "Kayıtlı veriler hasarlı.", "Kaydedilemedi veya yüklenemedi.", "Diskte yeterli yer yok.", "Gereken: %0 KB",
			"Oyun devam ediyor.", "Oyun kapanıyor.", "Oyunun verilerini silin, sonra oyunu yeniden başlatın.", "Oyunun verileri bulunamadı.", "Oyunun verileri hasarlı.",
			"Klasör: %0", "Hata: %0", "Bir hata oluştu.", "Oyun büyük olasılıkla çöktü. Oyundan çıkabilirsiniz.", "Ekran klavyesi",
			"Metni yazın", "Parolayı yazın"}},
		{"hi", "गेम तैयार हो रहा है. पहली बार इसमें कुछ मिनट लगते हैं.", {}},
		{"id", "Menyiapkan game. Pertama kali butuh beberapa menit.", {
			"Ya", "Tidak", "OK", "Kembali", "Simpan",
			"Anda mendapatkan trofi perunggu.", "Anda mendapatkan trofi perak.", "Anda mendapatkan trofi emas.", "Anda mendapatkan trofi platinum.", "Data simpanan baru",
			"Pilih ini untuk membuat data simpanan baru.", "Tidak ada data simpanan.", "Hapus data simpanan", "Muat data simpanan", "Simpan data ini?",
			"Muat data ini?", "Hapus data ini?", "Ganti data ini?", "Data telah dihapus.", "Menyimpan…",
			"Memuat…", "Data simpanan rusak.", "Tidak dapat menyimpan atau memuat.", "Ruang di disk tidak cukup.", "Diperlukan: %0 KB",
			"Game berlanjut.", "Game akan ditutup.", "Hapus data game, lalu mulai game lagi.", "Data game tidak ditemukan.", "Data game rusak.",
			"Folder: %0", "Kesalahan: %0", "Terjadi kesalahan.", "Game mungkin mengalami crash. Anda dapat keluar.", "Keyboard di layar",
			"Ketik teks", "Ketik kata sandi"}},
		{"vi", "Đang chuẩn bị game. Lần đầu mất vài phút.", {}},
		{"th", "กำลังเตรียมเกมให้พร้อม ครั้งแรกใช้เวลาไม่กี่นาที", {}},
		{"ar", "جارٍ تجهيز اللعبة. تستغرق المرة الأولى بضع دقائق.", {}},
		{"en-x-pirate", "Makin' the game ready to sail. The first time takes a few minutes.", {
			"Aye", "Nay", "Aye", "Back", "Stow it",
			"Ye've plundered a bronze trophy!", "Ye've plundered a silver trophy!", "Ye've plundered a gold trophy!", "Ye've plundered a platinum trophy!", "New save",
			"Pick this to make a new save.", "There be no saved data.", "Delete a save", "Load a save", "Save this data?",
			"Load this data?", "Delete this data?", "Replace this data?", "The data was deleted.", "Savin'…",
			"Loadin'…", "The saved data be damaged.", "Blimey, couldn't save or load.", "There ain't enough room on the disk.", "Needed: %0 KB",
			"The game sails on.", "The game ends here.", "Delete the game's data, then start the game again.", "The game's data wasn't found.", "The game's data be damaged.",
			"Folder: %0", "Error: %0", "Blimey, there be an error.", "The game has likely crashed on the rocks. Ye can abandon ship.", "On-screen keyboard",
			"Type the text", "Type the password"}},
	};

	const Words& choose()
	{
		PogueOverlaySettings settings;
		pogue_overlay_settings_init(&settings);
		std::string wanted = settings.language ? settings.language : "";
		for (const char* name : {"LC_ALL", "LC_MESSAGES", "LANG"})
			if (const char* value = std::getenv(name); value && wanted.empty())
				wanted = value;
		std::replace(wanted.begin(), wanted.end(), '_', '-');
		wanted = wanted.substr(0, wanted.find_first_of(".@"));
		const std::string first = wanted.substr(0, wanted.find('-'));
		if (first == "zh")
			wanted = wanted.starts_with("zh-TW") || wanted.starts_with("zh-HK") || wanted.starts_with("zh-MO") || wanted.starts_with("zh-Hant") ? "zh-TW" : "zh-CN";
		else if (first == "pt")
			wanted = "pt-BR";
		else if (first == "in")
			wanted = "id";
		for (const std::string& name : {wanted, first})
			for (const Words& each : s_words)
				if (name == each.language)
					return each;
		return s_words[0];
	}

	const Words& words()
	{
		static const Words& chosen = choose();
		return chosen;
	}

	std::string t(word which)
	{
		return (words().windows[0] ? words() : s_words[0]).windows[which];
	}
}

std::string wait_text()
{
	return words().wait;
}

std::string window_text(localized_string_id id)
{
	switch (id)
	{
	case localized_string_id::RSX_OVERLAYS_TROPHY_BRONZE:
		return t(bronze) + "\n%0";
	case localized_string_id::RSX_OVERLAYS_TROPHY_SILVER:
		return t(silver) + "\n%0";
	case localized_string_id::RSX_OVERLAYS_TROPHY_GOLD:
		return t(gold) + "\n%0";
	case localized_string_id::RSX_OVERLAYS_TROPHY_PLATINUM:
		return t(platinum) + "\n%0";
	case localized_string_id::RSX_OVERLAYS_MSG_DIALOG_YES:
		return t(yes);
	case localized_string_id::RSX_OVERLAYS_MSG_DIALOG_NO:
		return t(no);
	case localized_string_id::RSX_OVERLAYS_MSG_DIALOG_CANCEL:
	case localized_string_id::RSX_OVERLAYS_OSK_DIALOG_CANCEL:
	case localized_string_id::RSX_OVERLAYS_LIST_CANCEL:
		return t(back);
	case localized_string_id::RSX_OVERLAYS_MSG_DIALOG_OK:
	case localized_string_id::RSX_OVERLAYS_OSK_DIALOG_ACCEPT:
	case localized_string_id::RSX_OVERLAYS_LIST_SELECT:
		return t(ok);
	case localized_string_id::RSX_OVERLAYS_SAVE_DIALOG_DELETE:
		return t(delete_a_save);
	case localized_string_id::RSX_OVERLAYS_SAVE_DIALOG_LOAD:
		return t(load_a_save);
	case localized_string_id::RSX_OVERLAYS_SAVE_DIALOG_SAVE:
		return t(save);
	case localized_string_id::RSX_OVERLAYS_OSK_DIALOG_ENTER_TEXT:
		return t(type_text);
	case localized_string_id::RSX_OVERLAYS_OSK_DIALOG_ENTER_PASSWORD:
		return t(type_password);
	case localized_string_id::CELL_OSK_DIALOG_TITLE:
		return t(keyboard);
	case localized_string_id::CELL_GAME_ERROR_BROKEN_GAMEDATA:
	case localized_string_id::CELL_GAME_ERROR_BROKEN_HDDGAME:
		return t(data_damaged) + "\n" + t(goes_on);
	case localized_string_id::CELL_GAME_ERROR_BROKEN_EXIT_GAMEDATA:
	case localized_string_id::CELL_GAME_ERROR_BROKEN_EXIT_HDDGAME:
		return t(data_damaged) + "\n" + t(ends);
	case localized_string_id::CELL_GAME_ERROR_NOSPACE:
		return t(no_room) + "\n" + t(goes_on) + "\n" + t(needed);
	case localized_string_id::CELL_GAME_ERROR_NOSPACE_EXIT:
		return t(no_room) + "\n" + t(ends) + "\n" + t(needed);
	case localized_string_id::CELL_GAME_ERROR_DIR_NAME:
		return t(folder);
	case localized_string_id::CELL_GAME_DATA_EXIT_BROKEN:
	case localized_string_id::CELL_HDD_GAME_EXIT_BROKEN:
		return t(an_error) + "\n\n" + t(delete_data);
	case localized_string_id::CELL_HDD_GAME_CHECK_NOSPACE:
	case localized_string_id::CELL_GAMEDATA_CHECK_NOSPACE:
		return t(no_room) + "\n" + t(needed);
	case localized_string_id::CELL_HDD_GAME_CHECK_BROKEN:
	case localized_string_id::CELL_GAMEDATA_CHECK_BROKEN:
		return t(data_damaged) + "\n" + t(folder);
	case localized_string_id::CELL_HDD_GAME_CHECK_NODATA:
	case localized_string_id::CELL_GAMEDATA_CHECK_NODATA:
		return t(data_missing) + "\n" + t(folder);
	case localized_string_id::CELL_HDD_GAME_CHECK_INVALID:
	case localized_string_id::CELL_GAMEDATA_CHECK_INVALID:
		return t(error);
	case localized_string_id::CELL_SAVEDATA_CB_BROKEN:
		return t(save_damaged);
	case localized_string_id::CELL_SAVEDATA_CB_FAILURE:
		return t(save_failed);
	case localized_string_id::CELL_SAVEDATA_CB_NO_DATA:
	case localized_string_id::CELL_SAVEDATA_NO_DATA:
		return t(no_saves);
	case localized_string_id::CELL_SAVEDATA_CB_NO_SPACE:
		return t(no_room) + "\n\n" + t(needed);
	case localized_string_id::CELL_SAVEDATA_NEW_SAVED_DATA_TITLE:
		return t(new_save);
	case localized_string_id::CELL_SAVEDATA_NEW_SAVED_DATA_SUB_TITLE:
		return t(choose_new);
	case localized_string_id::CELL_SAVEDATA_SAVE_CONFIRMATION:
		return t(ask_save);
	case localized_string_id::CELL_SAVEDATA_DELETE_CONFIRMATION:
	case localized_string_id::CELL_SAVEDATA_DELETE:
		return t(ask_delete) + "\n\n%0";
	case localized_string_id::CELL_SAVEDATA_DELETE_SUCCESS:
		return t(deleted) + "\n\n%0";
	case localized_string_id::CELL_SAVEDATA_SAVE:
		return t(ask_save) + "\n\n%0";
	case localized_string_id::CELL_SAVEDATA_LOAD:
		return t(ask_load) + "\n\n%0";
	case localized_string_id::CELL_SAVEDATA_OVERWRITE:
		return t(ask_replace) + "\n\n%0";
	case localized_string_id::CELL_SAVEDATA_AUTOSAVE:
		return t(saving);
	case localized_string_id::CELL_SAVEDATA_AUTOLOAD:
		return t(loading);
	case localized_string_id::EMULATION_FROZEN:
		return t(crashed);
	default:
		break;
	}
	// Those of the console's own errors, which come with a number
	if (id >= localized_string_id::CELL_MSG_DIALOG_ERROR_DEFAULT && id <= localized_string_id::CELL_MSG_DIALOG_ERROR_8001003E)
		return t(an_error) + "\n(%0)";
	return {};
}

// For the fonts (patches/): which of the console's Chinese characters are looked for first
namespace rsx::overlays
{
	bool chinese_first()
	{
		return std::string_view(words().language).starts_with("zh");
	}
}
