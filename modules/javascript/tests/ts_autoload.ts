// TypeScript Autoload singleton tested by JS and TS
export enum GameState {
    Idle,
    Playing = 5,
    Paused,
    Label = "OK",
}

export interface PlayerInfo {
    name: string;
    score: number;
}

@class_name("TSAutoloadClass")
export default class TSAutoload extends Node {
    @signal("new_score")
    score_changed;

    @export
    max_score: number = 1000;

    public current_score: number = 0;
    private state: GameState = GameState.Playing;

    public add_score(amount: number): number {
        const info: PlayerInfo = { name: "Hero", score: amount };
        this.current_score += info.score;
        this.emit_signal("score_changed", this.current_score);
        return this.current_score;
    }

    public get_state(): GameState {
        return this.state;
    }

    public format_generic<T>(val: T): string {
        return `val=${val}`;
    }

    public compute_with_as(x: any): number {
        return (x as number) * 2;
    }
}
