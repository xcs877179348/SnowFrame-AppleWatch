import Foundation

enum SnowMountainScene: Int, CaseIterable, Identifiable, Codable {
    case meili = 0
    case gonggaClose = 1
    case gonggaWide = 2

    var id: Int { rawValue }

    var bridgeID: SnowSceneID {
        switch self {
        case .meili: return .meili
        case .gonggaClose: return .gonggaClose
        case .gonggaWide: return .gonggaWide
        }
    }

    var title: String {
        switch self {
        case .meili: return "梅里雪山"
        case .gonggaClose: return "贡嘎近景"
        case .gonggaWide: return "贡嘎远景"
        }
    }

    var shortTitle: String {
        switch self {
        case .meili: return "梅里"
        case .gonggaClose: return "贡嘎·近"
        case .gonggaWide: return "贡嘎·远"
        }
    }

    var subtitle: String {
        switch self {
        case .meili: return "卡瓦格博东坡 · 明永冰川"
        case .gonggaClose: return "主峰雪脊与岩壁 · 6740m+"
        case .gonggaWide: return "蜀山之王全景 · 傍晚金山"
        }
    }

    var elevation: String {
        switch self {
        case .meili: return "6,740 m"
        case .gonggaClose: return "7,556 m"
        case .gonggaWide: return "7,556 m"
        }
    }

    var coordinateLabel: String {
        switch self {
        case .meili: return "28.44°N  98.68°E"
        case .gonggaClose, .gonggaWide: return "29.60°N  101.88°E"
        }
    }

    func next() -> SnowMountainScene {
        let all = Self.allCases
        return all[(rawValue + 1) % all.count]
    }

    func previous() -> SnowMountainScene {
        let all = Self.allCases
        return all[(rawValue - 1 + all.count) % all.count]
    }
}
