using UnityEngine;

public class Meter : MonoBehaviour
{
    public int score;

    void Update()
    {
        Tick();
    }

    void Tick()
    {
        score = 1;
    }
}
