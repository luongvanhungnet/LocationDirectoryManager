import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window
    width: 1180; height: 780; minimumWidth: 940; minimumHeight: 640
    visible: true; title: "Địa điểm của tôi"
    color: "#f3f6fa"
    property string selectedId: ""
    property var selectedPlace: ({})
    header: ToolBar {
        RowLayout {
            anchors.fill: parent; anchors.margins: 10
            Label { text: "◈  ĐỊA ĐIỂM CỦA TÔI"; font.bold: true; font.pixelSize: 20; Layout.fillWidth: true }
            Label { text: backend.online ? "● TLS đã kết nối" : "○ Offline"; color: backend.online ? "#16835e" : "#815f25" }
            Button { text: "Đồng bộ"; enabled: backend.authenticated; onClicked: backend.sync() }
            Button { text: "Đăng xuất"; visible: backend.authenticated; onClicked: backend.logout() }
        }
    }
    footer: Label { text: backend.status; padding: 12; color: "#334155"; wrapMode: Text.Wrap }
    ColumnLayout {
        anchors.fill: parent; anchors.margins: 22; spacing: 16
        GroupBox {
            title: "Kết nối máy chủ"; Layout.fillWidth: true
            RowLayout {
                anchors.fill: parent
                TextField { id: host; text: "localhost"; placeholderText: "Máy chủ"; Layout.preferredWidth: 150 }
                SpinBox { id: port; from: 1; to: 65535; value: 7443; editable: true }
                TextField { id: ca; placeholderText: "Đường dẫn CA PEM (để trống: CA hệ thống)"; Layout.fillWidth: true }
                Button { text: "Kết nối TLS"; onClicked: backend.connectServer(host.text,port.value,ca.text) }
            }
        }
        Pane {
            visible: !backend.authenticated; Layout.fillWidth: true; Layout.fillHeight: true
            ColumnLayout {
                anchors.centerIn: parent; width: 390; spacing: 14
                Label { text: "Những nơi bạn muốn quay lại"; font.pixelSize: 25; font.bold: true; wrapMode: Text.Wrap; Layout.fillWidth: true }
                Label { text: "Lưu địa điểm, chia sẻ với bạn bè và mang danh mục theo bạn."; wrapMode: Text.Wrap; Layout.fillWidth: true }
                TextField { id: username; placeholderText: "Tên tài khoản"; Layout.fillWidth: true }
                TextField { id: password; placeholderText: "Mật khẩu (ít nhất 10 ký tự)"; echoMode: TextInput.Password; Layout.fillWidth: true }
                TextField { id: displayName; placeholderText: "Tên hiển thị (khi đăng ký)"; Layout.fillWidth: true }
                RowLayout {
                    Button { text: "Đăng nhập"; highlighted: true; onClicked: {backend.login(username.text,password.text);password.clear()} }
                    Button { text: "Đăng ký"; onClicked: {backend.registerUser(username.text,password.text,displayName.text);password.clear()} }
                    Button { text: "Mở offline"; onClicked: backend.openOffline(username.text) }
                }
                Label { text: "Offline dùng dữ liệu đã lưu trên máy này; chỉ mở trên máy cá nhân đáng tin cậy."; wrapMode: Text.Wrap; Layout.fillWidth: true; color: "#64748b" }
            }
        }
        ColumnLayout {
            visible: backend.authenticated; Layout.fillWidth: true; Layout.fillHeight: true
            TabBar {
                id: tabs; Layout.fillWidth: true
                TabButton { text: "Danh mục" }
                TabButton { text: "Chia sẻ · " + backend.notifications.length }
                TabButton { text: "Sao lưu" }
                TabButton { text: "Hồ sơ & bạn bè" }
            }
            StackLayout {
                currentIndex: tabs.currentIndex; Layout.fillWidth: true; Layout.fillHeight: true
                ColumnLayout {
                    RowLayout {
                        TextField {
                            id: search
                            placeholderText: "Tìm tên, địa chỉ, thẻ…"
                            Layout.fillWidth: true
                            readonly property string foldedText: backend.foldSearchText(text)
                        }
                        ComboBox { id: filter; model: ["Tất cả", "Ăn uống", "Cà phê", "Rạp phim", "Thời trang", "Khác"] }
                        CheckBox { id: onlyFavorite; text: "Yêu thích" }
                        Button { text: "+ Thêm địa điểm"; highlighted: true; onClicked: window.editPlace({}) }
                    }
                    Label { text: backend.places.length + " địa điểm trong danh mục"; color: "#64748b" }
                    ScrollView {
                        Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                        ListView {
                            model: backend.places; spacing: 10
                            delegate: Pane {
                                required property var modelData
                                width: ListView.view.width
                                readonly property string searchableText: backend.foldSearchText(
                                    modelData.name + " " + (modelData.address || "") + " " + (modelData.tags || ""))
                                property bool match: (filter.currentIndex === 0 || modelData.category === filter.currentText)
                                    && (!onlyFavorite.checked || modelData.favorite)
                                    && searchableText.indexOf(search.foldedText) >= 0
                                visible: match; height: match ? content.implicitHeight+24 : 0
                                background: Rectangle { color: "white"; radius: 10; border.color: "#dce4ed" }
                                RowLayout {
                                    id: content; anchors.fill: parent
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        Label { text: (modelData.favorite ? "★ " : "") + modelData.name; font.bold: true; font.pixelSize: 18 }
                                        Label { text: modelData.category + " · " + (modelData.address || ""); wrapMode: Text.Wrap; Layout.fillWidth: true }
                                        Label { text: modelData.notes || ""; visible: text.length>0; wrapMode: Text.Wrap; Layout.fillWidth: true; color: "#64748b" }
                                        Label { text: modelData.tags || ""; visible: text.length>0; color: "#64748b" }
                                        Label { text: "↗ Được chia sẻ bởi @" + (modelData.shared_by || ""); visible: !!modelData.shared_by; color: "#146c55"; font.bold: true }
                                    }
                                    Button { text: "Sửa"; onClicked: window.editPlace(modelData) }
                                    Button { text: "Chia sẻ"; onClicked: {window.selectedId=modelData.id;shareDialog.open()} }
                                    Button { text: "Xóa"; onClicked: {window.selectedId=modelData.id;deleteDialog.open()} }
                                }
                            }
                        }
                    }
                }
                ColumnLayout {
                    Button { text: "Làm mới thông báo"; onClicked: backend.refreshNotifications() }
                    Label { text: "Bạn bè gửi địa điểm cho bạn. Chấp nhận để lưu vào danh mục cá nhân." }
                    ListView {
                        Layout.fillWidth: true; Layout.fillHeight: true; model: backend.notifications; spacing: 10; clip: true
                        delegate: Pane {
                            required property var modelData
                            width: ListView.view.width
                            RowLayout {
                                anchors.fill: parent
                                Label { text: "@"+modelData.sender+" chia sẻ: "+modelData.place.name; Layout.fillWidth: true }
                                Button { text: "Lưu địa điểm"; onClicked: backend.respond(modelData.id,true) }
                                Button { text: "Từ chối"; onClicked: backend.respond(modelData.id,false) }
                            }
                        }
                    }
                }
                ColumnLayout {
                    RowLayout {
                        Button { text: "Tạo bản sao lưu"; highlighted: true; onClicked: backend.createBackup() }
                        Button { text: "Làm mới"; onClicked: backend.listBackups() }
                    }
                    Label { text: "Bản sao lưu nằm trên server. Khôi phục sẽ thay thế danh mục hiện tại." }
                    ListView {
                        Layout.fillWidth: true; Layout.fillHeight: true; model: backend.backups; clip: true
                        delegate: ItemDelegate {
                            required property var modelData
                            width: ListView.view.width
                            text: "#"+modelData.id+" · "+modelData.created_at+" · "+modelData.count+" địa điểm — Khôi phục"
                            onClicked: {restoreDialog.backupId=modelData.id;restoreDialog.open()}
                        }
                    }
                }
                ColumnLayout {
                    RowLayout {
                        TextField { id: profileName; placeholderText: "Tên hiển thị mới" }
                        Button { text: "Cập nhật hồ sơ"; onClicked: backend.updateProfile(profileName.text) }
                    }
                    RowLayout {
                        TextField { id: friendQuery; placeholderText: "Tìm bạn theo tên tài khoản" }
                        Button { text: "Tìm kiếm"; onClicked: backend.searchUsers(friendQuery.text) }
                    }
                    ListView {
                        Layout.fillWidth: true; Layout.fillHeight: true; model: backend.users
                        delegate: Label { required property var modelData; text: "@"+modelData.username+" · "+modelData.display_name; padding: 10 }
                    }
                }
            }
        }
    }
    function editPlace(p) {
        selectedId=p.id || "";placeName.text=p.name || "";placeCategory.currentIndex=Math.max(0,placeCategory.find(p.category || "Ăn uống"));placeAddress.text=p.address || "";placeNotes.text=p.notes || "";placeTags.text=p.tags || "";placeFavorite.checked=!!p.favorite;editDialog.open()
    }
    Dialog {
        id: editDialog; title: selectedId ? "Sửa địa điểm" : "Thêm địa điểm"; modal: true; anchors.centerIn: parent; width: 470
        standardButtons: Dialog.Save | Dialog.Cancel
        onAccepted: backend.savePlace(selectedId,placeName.text,placeCategory.currentText,placeAddress.text,placeNotes.text,placeTags.text,placeFavorite.checked)
        ColumnLayout {
            anchors.fill: parent
            TextField { id: placeName; placeholderText: "Tên địa điểm *"; Layout.fillWidth: true; maximumLength: 200 }
            ComboBox { id: placeCategory; model: ["Ăn uống","Cà phê","Rạp phim","Thời trang","Khác"]; Layout.fillWidth: true }
            TextField { id: placeAddress; placeholderText: "Địa chỉ"; Layout.fillWidth: true }
            TextArea { id: placeNotes; placeholderText: "Ghi chú"; Layout.fillWidth: true; wrapMode: TextEdit.Wrap }
            TextField { id: placeTags; placeholderText: "Thẻ: cuối tuần, gia đình…"; Layout.fillWidth: true }
            CheckBox { id: placeFavorite; text: "Đánh dấu yêu thích" }
        }
    }
    Dialog {
        id: shareDialog; title: "Chia sẻ địa điểm"; modal: true; anchors.centerIn: parent; standardButtons: Dialog.Ok | Dialog.Cancel
        TextField { id: recipient; placeholderText: "Tên tài khoản bạn bè" }
        onAccepted: backend.share(selectedId,recipient.text)
    }
    Dialog {
        id: deleteDialog; title: "Xóa địa điểm này?"; modal: true; anchors.centerIn: parent; standardButtons: Dialog.Yes | Dialog.No
        onAccepted: backend.deletePlace(selectedId)
    }
    Dialog {
        id: restoreDialog; property double backupId: 0
        title: "Khôi phục bản sao lưu?"; modal: true; anchors.centerIn: parent; standardButtons: Dialog.Yes | Dialog.No
        Label { text: "Danh mục hiện tại và thay đổi offline sẽ được thay thế." }
        onAccepted: backend.restore(backupId)
    }
}
